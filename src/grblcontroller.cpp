#include "grblcontroller.h"

#include "grblstrings.h"

#include <QRegularExpression>
#include <QSerialPort>
#include <QTime>
#include <QTcpSocket>
#include <algorithm>
#include <array>
#include <cmath>

namespace {

constexpr int kStatusIntervalMs = 200;
constexpr int kOverrideSpacingMs = 40;
constexpr int kTransitionGraceMs = 700;
constexpr char kCtrlX = 0x18;
constexpr char kJogCancel = char(0x85);

QString fmt(double v)
{
    QString s = QString::number(v, 'f', 4);
    if (s.contains(QLatin1Char('.'))) {
        while (s.endsWith(QLatin1Char('0')))
            s.chop(1);
        if (s.endsWith(QLatin1Char('.')))
            s.chop(1);
    }
    if (s == QLatin1String("-0"))
        s = QStringLiteral("0");
    return s;
}

bool isSystemCommand(const QByteArray &t)
{
    return t.startsWith('$') && !t.startsWith("$J=");
}

// Commands after which OpenBuilds refreshes the parser state with $G.
bool changesModalState(const QString &line)
{
    static const QRegularExpression re(
        QStringLiteral("(G5[4-9]|G1[7-9]|G2[01]|G9[0134]|G91\\.1|G40|G43\\.1|G49|M[0-9]+|T[0-9]+)"),
        QRegularExpression::CaseInsensitiveOption);
    return !line.startsWith(QLatin1String("$J="), Qt::CaseInsensitive) && re.match(line).hasMatch();
}

} // namespace

GrblController::GrblController(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<FirmwareInfo>();
    qRegisterMetaType<MachineStatus>();

    m_detectTimer.setSingleShot(true);
    connect(&m_detectTimer, &QTimer::timeout, this, &GrblController::detectionStep);

    m_statusTimer.setInterval(kStatusIntervalMs);
    connect(&m_statusTimer, &QTimer::timeout, this, [this] {
        if (m_connection == Connection::Connected)
            writeRaw("?");
    });

    m_overrideTimer.setInterval(kOverrideSpacingMs);
    connect(&m_overrideTimer, &QTimer::timeout, this, [this] {
        if (m_overrideBytes.isEmpty()) {
            m_overrideTimer.stop();
            return;
        }
        writeRaw(QByteArray(1, m_overrideBytes.dequeue()));
        m_lastOverrideByte.restart();
    });

    m_stopTimer.setSingleShot(true);
    m_stopTimer.setInterval(3000);
    connect(&m_stopTimer, &QTimer::timeout, this, [this] {
        if (m_jobState == JobState::Stopping) {
            finishJob(false, tr("Stopped by user"));
            softReset();
        }
    });

    m_resetTimer.setSingleShot(true);
    m_resetTimer.setInterval(2500);
    connect(&m_resetTimer, &QTimer::timeout, this, [this] {
        // No welcome message after a reset or alarm: assume the controller
        // discarded its buffers anyway so streaming cannot stall.
        m_awaitingReset = false;
        dropPending();
        pump();
    });
}

void GrblController::dropPending()
{
    // Anything queued or in flight is gone. If the startup queries were among
    // them, ask again once the machine is idle.
    auto hadInit = [](const QQueue<Pending> &q) {
        for (const Pending &p : q) {
            if (p.silent && (p.text == "$I" || p.text == "$$"))
                return true;
        }
        return false;
    };
    if (m_detected && (hadInit(m_queue) || hadInit(m_inFlight) || m_settings.isEmpty() || m_firmware.rxBufferSize == 0))
        m_initPending = true;
    failQueries(m_inFlight);
    clearQueue();
    m_inFlight.clear();
    m_inFlightBytes = 0;
    m_exclusiveInFlight = false;
    m_stallClock.invalidate();
}

bool GrblController::hasPendingJog() const
{
    return std::any_of(m_inFlight.cbegin(), m_inFlight.cend(), [](const Pending &p) { return p.text.startsWith("$J="); });
}

bool GrblController::inFlightHasDwell() const
{
    // During G4 Grbl reports Idle with an empty buffer while the "ok" is
    // legitimately still pending.
    static const QRegularExpression dwell(QStringLiteral("G0*4(?![0-9.])"), QRegularExpression::CaseInsensitiveOption);
    return std::any_of(m_inFlight.cbegin(), m_inFlight.cend(),
                       [](const Pending &p) { return dwell.match(QString::fromLatin1(p.text)).hasMatch(); });
}

GrblController::~GrblController()
{
    disconnectFromController();
}

// ---------------------------------------------------------------------------
// Connection
// ---------------------------------------------------------------------------

void GrblController::connectSerial(const QString &portName, int baud)
{
    disconnectFromController();

    auto *port = new QSerialPort(this);
    port->setPortName(portName);
    port->setBaudRate(baud);
    port->setDataBits(QSerialPort::Data8);
    port->setParity(QSerialPort::NoParity);
    port->setStopBits(QSerialPort::OneStop);
    port->setFlowControl(QSerialPort::NoFlowControl);

    if (!port->open(QIODevice::ReadWrite)) {
        emit message(MessageKind::Error, tr("Could not open %1: %2").arg(portName, port->errorString()));
        port->deleteLater();
        return;
    }
    connect(port, &QSerialPort::errorOccurred, this, [this, port](QSerialPort::SerialPortError e) {
        if (e == QSerialPort::NoError || port != m_serial)
            return;
        if (e == QSerialPort::ResourceError || e == QSerialPort::PermissionError || e == QSerialPort::DeviceNotFoundError) {
            emit message(MessageKind::Error, tr("Port error: %1").arg(port->errorString()));
            disconnectFromController();
        }
    });

    m_serial = port;
    m_connectionDescription = QStringLiteral("%1 @ %2").arg(portName).arg(baud);
    emit message(MessageKind::Info, tr("Port %1 open, detecting controller...").arg(m_connectionDescription));
    attachDevice(port);
}

void GrblController::connectTcp(const QString &host, quint16 port)
{
    disconnectFromController();

    auto *sock = new QTcpSocket(this);
    m_socket = sock;
    m_connectionDescription = QStringLiteral("%1:%2").arg(host).arg(port);
    setConnection(Connection::Connecting);
    emit message(MessageKind::Info, tr("Connecting to %1...").arg(m_connectionDescription));

    connect(sock, &QTcpSocket::connected, this, [this, sock] {
        if (sock != m_socket)
            return;
        emit message(MessageKind::Info, tr("Connected to %1, detecting controller...").arg(m_connectionDescription));
        attachDevice(sock);
    });
    connect(sock, &QTcpSocket::errorOccurred, this, [this, sock](QAbstractSocket::SocketError) {
        if (sock != m_socket)
            return;
        emit message(MessageKind::Error, tr("Network error: %1").arg(sock->errorString()));
        disconnectFromController();
    });
    sock->connectToHost(host, port);
}

void GrblController::attachDevice(QIODevice *dev)
{
    m_device = dev;
    connect(dev, &QIODevice::readyRead, this, &GrblController::onReadyRead);
    setConnection(Connection::Connecting);

    // Detection: boards with auto-reset (Arduino) print a welcome message on
    // open. A controller that is already running answers a status query, so
    // it is identified with $I and never reset (it may be moving). Only if
    // neither happens: Ctrl-X, then DTR + Ctrl-X, then give up.
    // (No bare newline is sent: its stray "ok" could be mistaken for the
    // reply to $I.)
    m_detectAttempt = 0;
    writeRaw("?");
    // Network links (WiFi/ESP32) can be slow to answer; don't reset early.
    m_detectTimer.start(m_socket ? 1500 : 600);
}

void GrblController::detectionStep()
{
    if (m_detected || !m_device)
        return;
    if (m_welcomeSeen) {
        finishDetection();
        return;
    }
    ++m_detectAttempt;
    // Serial: Ctrl-X, then DTR toggle + Ctrl-X, then give up.
    // Network: ask for status once more, then Ctrl-X, then give up.
    if (m_detectAttempt == 1 && m_socket) {
        writeRaw("?");
        m_detectTimer.start(1500);
    } else if (m_detectAttempt == 1 || (m_detectAttempt == 2 && m_socket)) {
        emit message(MessageKind::Info, tr("No response yet, sending soft reset (Ctrl-X)"));
        writeRaw(QByteArray(1, kCtrlX));
        m_detectTimer.start(m_socket ? 2500 : 1200);
    } else if (m_detectAttempt == 2 && m_serial) {
        emit message(MessageKind::Info, tr("Still nothing, toggling DTR and resetting"));
        m_serial->setDataTerminalReady(false);
        QTimer::singleShot(100, this, [this, dev = QPointer<QSerialPort>(m_serial)] {
            if (!dev || dev != m_serial || m_detected)
                return;
            m_serial->setDataTerminalReady(true);
            writeRaw(QByteArray(1, kCtrlX));
        });
        m_detectTimer.start(2500);
    } else {
        emit message(MessageKind::Error,
                     tr("No response from a Grbl controller on %1. Check the port, baud rate and that the controller is powered.")
                         .arg(m_connectionDescription));
        disconnectFromController();
    }
}

void GrblController::disconnectFromController()
{
    const bool wasConnected = m_connection != Connection::Disconnected;
    if (m_device && m_device->isOpen()) {
        // Don't leave the machine moving with nobody connected to stop it.
        QByteArray stop;
        if (m_continuousJog || m_status.state == QLatin1String("Jog"))
            stop.append(kJogCancel);
        if (m_jobState == JobState::Running || m_jobState == JobState::Stopping)
            stop.append('!');
        if (!stop.isEmpty()) {
            m_device->write(stop);
            if (m_serial)
                m_serial->waitForBytesWritten(200);
            else if (m_socket)
                m_socket->waitForBytesWritten(200);
            if (stop.contains('!'))
                emit message(MessageKind::Warning, tr("Job interrupted by disconnect: feed hold sent"));
        }
    }
    if (m_jobState != JobState::Idle)
        finishJob(false, tr("Disconnected"));

    m_detectTimer.stop();
    m_statusTimer.stop();
    m_overrideTimer.stop();
    m_stopTimer.stop();
    m_resetTimer.stop();

    if (m_serial) {
        m_serial->disconnect(this);
        if (m_serial->isOpen())
            m_serial->close();
        m_serial->deleteLater();
        m_serial = nullptr;
    }
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    m_device = nullptr;
    resetSession();
    if (wasConnected) {
        emit message(MessageKind::Info, tr("Disconnected"));
        setConnection(Connection::Disconnected);
        emit statusChanged(m_status);
    }
}

void GrblController::clearQueue()
{
    failQueries(m_queue);
    m_queue.clear();
}

void GrblController::failQueries(const QQueue<Pending> &lost)
{
    for (const Pending &p : lost) {
        if (p.queryId == 0)
            continue;
        const QueryHandler h = m_queries.take(p.queryId);
        if (!h.callback)
            continue;
        // Deferred: callers may be in the middle of updating the queues.
        QTimer::singleShot(0, this, [h] {
            if (h.context)
                h.callback(false, -1, {});
        });
    }
}

void GrblController::resetSession()
{
    m_rxBuffer.clear();
    m_firmware = FirmwareInfo{};
    m_status = MachineStatus{};
    m_settings.clear();
    m_modalState.clear();
    m_detected = false;
    m_initPending = false;
    m_welcomeSeen = false;
    m_announcePending = false;
    failQueries(m_inFlight);
    clearQueue();
    m_inFlight.clear();
    m_queryLines.clear();
    m_inFlightBytes = 0;
    m_exclusiveInFlight = false;
    m_awaitingReset = false;
    m_overrideBytes.clear();
    m_continuousJog = false;
    m_jogCancelPending = false;
    m_stallClock.invalidate();
}

void GrblController::setConnection(Connection c)
{
    if (m_connection == c)
        return;
    m_connection = c;
    emit connectionChanged(c);
}

double GrblController::setting(int number, double fallback) const
{
    bool ok = false;
    const double v = m_settings.value(number).toDouble(&ok);
    return ok ? v : fallback;
}

// ---------------------------------------------------------------------------
// Receiving
// ---------------------------------------------------------------------------

void GrblController::onReadyRead()
{
    if (!m_device)
        return;
    m_rxBuffer.append(m_device->readAll());
    int nl;
    while ((nl = m_rxBuffer.indexOf('\n')) >= 0) {
        QByteArray raw = m_rxBuffer.left(nl);
        m_rxBuffer.remove(0, nl + 1);
        // Drop CR and any stray control/binary bytes.
        QByteArray clean;
        clean.reserve(raw.size());
        for (char c : raw) {
            if ((c >= 0x20 && c < 0x7f) || c == '\t')
                clean.append(c);
        }
        handleLine(QString::fromLatin1(clean).trimmed());
        if (!m_device)
            return; // disconnected while handling
    }
}

void GrblController::handleLine(const QString &line)
{
    if (line.isEmpty())
        return;

    if (line.startsWith(QLatin1Char('<'))) {
        if (auto r = parseStatusReport(line))
            handleStatusReport(*r);
        return;
    }

    const bool frontSilent = !m_inFlight.isEmpty() && m_inFlight.head().silent;

    if (line == QLatin1String("ok")) {
        const bool show = !m_inFlight.isEmpty() && !m_inFlight.head().silent && m_inFlight.head().jobIndex < 0;
        if (show)
            emit message(MessageKind::Received, line);
        handleOk(false, 0);
        return;
    }
    if (line.startsWith(QLatin1String("error:"))) {
        handleOk(true, line.mid(6).toInt());
        return;
    }
    if (line.startsWith(QLatin1String("ALARM:"))) {
        const int code = line.mid(6).toInt();
        const QString desc = GrblStrings::alarm(code);
        m_status.state = QStringLiteral("Alarm");
        emit statusChanged(m_status);
        emit message(MessageKind::Error, tr("ALARM:%1 - %2").arg(code).arg(desc));
        if (m_jobState != JobState::Idle)
            finishJob(false, tr("Alarm %1: %2").arg(code).arg(desc));
        for (const Pending &p : std::as_const(m_queue)) {
            if (p.silent && (p.text == "$I" || p.text == "$$"))
                m_initPending = true;
        }
        clearQueue();
        m_jogCancelPending = false;
        emit alarm(code, desc);
        if (!m_inFlight.isEmpty())
            m_resetTimer.start();
        return;
    }
    if (line.startsWith(QLatin1String("Grbl")) || line.startsWith(QLatin1String("GrblHAL"))) {
        handleWelcome(line);
        return;
    }
    if (!m_inFlight.isEmpty() && m_inFlight.head().queryId != 0)
        m_queryLines.append(line);
    if (line.startsWith(QLatin1Char('$')) && line.contains(QLatin1Char('='))) {
        handleSetting(line);
        if (!frontSilent)
            emit message(MessageKind::Received, line);
        return;
    }
    if (line.startsWith(QLatin1String("[VER:"))) {
        // [VER:1.1f.20261123:] or [VER:1.1h.20190825:name]
        const QString body = line.mid(5, line.size() - 6);
        const QStringList parts = body.split(QLatin1Char(':')).first().split(QLatin1Char('.'));
        if (parts.size() >= 2)
            m_firmware.version = parts.at(0) + QLatin1Char('.') + parts.at(1);
        if (parts.size() >= 3)
            m_firmware.date = parts.at(2);
    } else if (line.startsWith(QLatin1String("[OPT:"))) {
        const QStringList p = line.mid(5, line.size() - 6).split(QLatin1Char(','));
        if (!p.isEmpty())
            m_firmware.options = p.at(0);
        if (p.size() >= 2)
            m_firmware.blockBufferSize = p.at(1).toInt();
        if (p.size() >= 3)
            m_firmware.rxBufferSize = p.at(2).toInt();
    } else if (line.startsWith(QLatin1String("[AXS:"))) {
        const QStringList p = line.mid(5, line.size() - 6).split(QLatin1Char(':'));
        if (p.size() >= 2)
            m_firmware.axisLetters = p.at(1);
    } else if (line.startsWith(QLatin1String("[FIRMWARE:grblHAL]"))) {
        m_firmware.platform = QStringLiteral("grblHAL");
        emit firmwareDetected(m_firmware);
    } else if (line.startsWith(QLatin1String("[GC:"))) {
        m_modalState = line.mid(4, line.size() - 5);
        emit modalStateChanged(m_modalState);
    } else if (line.startsWith(QLatin1String("[PRB:"))) {
        // [PRB:0.000,0.000,-1.000:1]
        const QString body = line.mid(5, line.size() - 6);
        const QStringList halves = body.split(QLatin1Char(':'));
        const QStringList v = halves.value(0).split(QLatin1Char(','));
        const bool success = halves.value(1) == QLatin1String("1");
        emit probeResult(v.value(0).toDouble(), v.value(1).toDouble(), v.value(2).toDouble(), success);
        emit message(success ? MessageKind::Success : MessageKind::Error,
                     success ? tr("Probe completed: %1").arg(line)
                             : tr("Probe failed - no contact within the specified distance"));
        return;
    } else if (line.startsWith(QLatin1String("[MSG:Reset to continue]"))) {
        emit message(MessageKind::Warning, tr("%1 - sending reset").arg(line));
        softReset();
        return;
    }

    if (!frontSilent)
        emit message(MessageKind::Received, line);
}

void GrblController::handleWelcome(const QString &line)
{
    // "GrblHAL 1.1f ['$' or '$HELP' for help]"
    // "Grbl 1.1h ['$' for help]"
    // "Grbl 3.6 [FluidNC v3.6.5 (wifi) '$' for help]"
    static const QRegularExpression ver(QStringLiteral("^Grbl(?:HAL)?\\s+(\\S+)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression fluid(QStringLiteral("FluidNC v(\\S+)"));

    if (line.contains(QLatin1String("FluidNC"))) {
        m_firmware.platform = QStringLiteral("FluidNC");
        m_firmware.version = fluid.match(line).captured(1);
    } else {
        if (line.startsWith(QLatin1String("GrblHAL")))
            m_firmware.platform = QStringLiteral("grblHAL");
        else if (m_firmware.platform.isEmpty())
            m_firmware.platform = QStringLiteral("Grbl");
        m_firmware.version = ver.match(line).captured(1);
    }

    controllerWasReset();
    emit message(MessageKind::Received, line);

    if (!m_detected) {
        // More than one welcome can arrive during detection (e.g. auto-reset
        // on open followed by our Ctrl-X). Anything sent before the last one
        // would be discarded, so wait for them to settle.
        m_welcomeSeen = true;
        m_detectTimer.start(300);
    } else {
        // The reset discarded anything in flight; request it all again.
        m_initPending = true;
        writeRaw("?");
        pump();
    }
}

void GrblController::finishDetection()
{
    m_detected = true;
    m_detectTimer.stop();
    setConnection(Connection::Connected);
    if (m_firmware.version.isEmpty()) {
        // Found via a status report: announce once $I has identified it.
        m_announcePending = true;
        emit message(MessageKind::Info, tr("Controller responding on %1 (not reset), identifying...").arg(m_connectionDescription));
    } else {
        announceFirmware();
    }
    // Build info, settings and parser state are requested once the machine
    // is Idle or in Alarm - Grbl rejects '$' commands while moving.
    m_initPending = true;
    m_statusTimer.start();
    writeRaw("?");
    pump();
    emit firmwareDetected(m_firmware);
}

void GrblController::announceFirmware()
{
    m_announcePending = false;
    bool ok = false;
    const double v = m_firmware.version.left(3).toDouble(&ok);
    if (ok && v < 1.1 && m_firmware.platform != QLatin1String("FluidNC")) {
        emit message(MessageKind::Error,
                     tr("Grbl %1 is outdated and not supported. Please upgrade to Grbl 1.1 or newer.").arg(m_firmware.version));
    }
    emit message(MessageKind::Success,
                 tr("Detected %1 %2 on %3").arg(m_firmware.platform, m_firmware.version, m_connectionDescription));
}

void GrblController::controllerWasReset()
{
    // A reset discards everything in the controller's buffers.
    m_resetTimer.stop();
    m_awaitingReset = false;
    dropPending();
    m_overrideBytes.clear();
    m_continuousJog = false;
    m_jogCancelPending = false;
    m_feedOvAssumed = m_feedOvTarget = 100;
    m_spindleOvAssumed = m_spindleOvTarget = 100;
    if (m_jobState != JobState::Idle)
        finishJob(false, tr("Controller was reset"));
}

void GrblController::handleSetting(const QString &line)
{
    const int eq = line.indexOf(QLatin1Char('='));
    bool ok = false;
    const int num = line.mid(1, eq - 1).toInt(&ok);
    if (!ok)
        return; // $N0=... startup blocks etc.
    m_settings.insert(num, line.mid(eq + 1).trimmed());
    m_settingsDirty = true;
}

void GrblController::handleStatusReport(const StatusReport &r)
{
    if (!m_detected && !m_welcomeSeen && m_device) {
        // A live controller answered without being reset.
        if (m_firmware.platform.isEmpty())
            m_firmware.platform = QStringLiteral("Grbl");
        finishDetection();
    }
    MachineStatus &s = m_status;
    s.state = r.state;
    s.subState = r.subState;
    if (r.axisCount > 0)
        s.axisCount = r.axisCount;
    if (r.hasWco)
        s.wco = r.wco;
    if (r.hasMPos) {
        s.mpos = r.mpos;
        for (int i = 0; i < kMaxAxes; ++i)
            s.wpos[i] = s.mpos[i] - s.wco[i];
    } else if (r.hasWPos) {
        s.wpos = r.wpos;
        for (int i = 0; i < kMaxAxes; ++i)
            s.mpos[i] = s.wpos[i] + s.wco[i];
    }
    if (r.hasOverrides) {
        s.feedOverride = r.feedOverride;
        s.rapidOverride = r.rapidOverride;
        s.spindleOverride = r.spindleOverride;
        if (m_overrideBytes.isEmpty() && (!m_lastOverrideByte.isValid() || m_lastOverrideByte.elapsed() > 400)) {
            m_feedOvAssumed = r.feedOverride;
            m_spindleOvAssumed = r.spindleOverride;
            // If a byte was merged or lost, nudge towards what the user asked for.
            if (m_overrideRetries < 3 && (m_feedOvTarget != r.feedOverride || m_spindleOvTarget != r.spindleOverride)) {
                ++m_overrideRetries;
                if (m_feedOvTarget != r.feedOverride)
                    setFeedOverride(m_feedOvTarget);
                if (m_spindleOvTarget != r.spindleOverride)
                    setSpindleOverride(m_spindleOvTarget);
            }
        }
    }
    if (r.hasFeed)
        s.feed = r.feed;
    if (r.hasSpindle)
        s.spindle = r.spindle;
    if (r.hasBuffer) {
        s.plannerFree = r.plannerFree;
        s.rxFree = r.rxFree;
    }
    s.pins = r.pins;
    if (r.hasAccessories)
        s.accessories = r.accessories;
    if (m_firmware.axisLetters.isEmpty() && r.axisCount > 0)
        m_firmware.axisLetters = QStringLiteral("XYZABC").left(r.axisCount);

    if (m_initPending && m_detected && !m_awaitingReset
        && (s.state == QLatin1String("Idle") || s.state == QLatin1String("Alarm"))) {
        m_initPending = false;
        for (const char *cmd : {"$I", "$$", "$G"})
            m_queue.enqueue({QByteArray(cmd), -1, true, true});
        pump();
    }

    // Jog cancel (0x85) is ignored by Grbl unless it is already jogging, so a
    // jog that was still on its way when cancelled is cancelled again here.
    if (m_jogCancelPending) {
        if (s.state == QLatin1String("Jog")) {
            writeRaw(QByteArray(1, kJogCancel));
        } else if (s.state != QLatin1String("Jog") && !hasPendingJog()) {
            m_jogCancelPending = false;
        }
    }

    // Watchdog: lines "in flight" but the controller says its receive buffer
    // is empty and it is idle. A reply was lost; resynchronise rather than
    // stall forever.
    const int rxSize = m_firmware.rxBufferSize;
    if (r.hasBuffer && rxSize > 0 && !m_inFlight.isEmpty() && s.state == QLatin1String("Idle")
        && r.rxFree >= rxSize - 1 && !m_awaitingReset && !inFlightHasDwell()) {
        if (!m_stallClock.isValid()) {
            m_stallClock.start();
        } else if (m_stallClock.elapsed() > 1500) {
            emit message(MessageKind::Warning,
                         tr("Lost a reply from the controller (%n command(s) unacknowledged) - resynchronising", nullptr,
                            int(m_inFlight.size())));
            const bool jobLines = std::any_of(m_inFlight.cbegin(), m_inFlight.cend(), [](const Pending &p) { return p.jobIndex >= 0; });
            if (jobLines && m_jobState != JobState::Idle) {
                for (const Pending &p : std::as_const(m_inFlight)) {
                    if (p.jobIndex >= 0)
                        ++m_jobAcked;
                }
                if (m_jobAcked >= m_job.lines.size()) {
                    m_waitForIdle = true;
                    m_idleReports = 0;
                }
            }
            m_inFlight.clear();
            m_inFlightBytes = 0;
            m_exclusiveInFlight = false;
            m_stallClock.invalidate();
            pump();
        }
    } else {
        m_stallClock.invalidate();
    }

    const bool held = s.state == QLatin1String("Hold") || s.state == QLatin1String("Door");
    const bool settled = !m_transitionClock.isValid() || m_transitionClock.elapsed() > kTransitionGraceMs;

    if (m_resumePending) {
        if (s.state == QLatin1String("Hold") && s.subState == 0) {
            writeRaw("~");
            m_transitionClock.restart();
            m_resumePending = false;
        } else if (s.state != QLatin1String("Hold") && settled) {
            m_resumePending = false; // never actually held
        }
    }

    switch (m_jobState) {
    case JobState::Running:
        if (held && settled && !m_resumePending) {
            m_pauseClock.restart();
            setJobState(JobState::Paused);
            emit message(MessageKind::Warning, tr("Job paused by the controller (%1)").arg(s.state));
        } else if (m_waitForIdle) {
            if (s.state == QLatin1String("Idle")) {
                if (++m_idleReports >= 2)
                    finishJob(true, tr("Completed"));
            } else {
                m_idleReports = 0;
            }
        }
        break;
    case JobState::Paused:
        if (!m_pausedForError && settled && s.state == QLatin1String("Run")) {
            // Resumed from the controller (cycle start button).
            m_jobPausedMs += m_pauseClock.elapsed();
            setJobState(JobState::Running);
            pump();
        }
        break;
    case JobState::Stopping:
        // Only trust reports generated after the feed hold was sent, and only
        // reset once motion has really stopped (Door:1..3 = still parking).
        if (settled
            && ((s.state == QLatin1String("Hold") && s.subState == 0) || s.state == QLatin1String("Idle")
                || s.state == QLatin1String("Alarm") || (s.state == QLatin1String("Door") && s.subState == 0))) {
            m_stopTimer.stop();
            finishJob(false, tr("Stopped by user"));
            softReset();
        }
        break;
    case JobState::Idle:
        break;
    }

    emit statusChanged(s);
}

void GrblController::handleOk(bool isError, int errorCode)
{
    if (m_inFlight.isEmpty()) {
        if (isError)
            emit message(MessageKind::Error, tr("error:%1 - %2").arg(errorCode).arg(GrblStrings::error(errorCode)));
        return; // e.g. reply to the detection newline
    }
    const Pending p = m_inFlight.dequeue();
    m_inFlightBytes -= int(p.text.size()) + 1;

    // Deliver a query's result once this reply has been fully processed.
    struct Deferred
    {
        std::function<void()> fn;
        ~Deferred()
        {
            if (fn)
                fn();
        }
    } deliver;
    if (p.queryId != 0) {
        const QueryHandler h = m_queries.take(p.queryId);
        const QStringList lines = std::exchange(m_queryLines, {});
        if (h.callback) {
            deliver.fn = [h, lines, isError, errorCode] {
                if (h.context)
                    h.callback(!isError, isError ? errorCode : 0, lines);
            };
        }
    }
    m_stallClock.invalidate();
    if (m_jogCancelPending && p.text.startsWith("$J="))
        writeRaw(QByteArray(1, kJogCancel)); // the jog has now been accepted; cancel it
    if (p.exclusive)
        m_exclusiveInFlight = false;

    if (m_inFlight.isEmpty())
        m_resetTimer.stop();

    if (p.text == "$I" && !isError) {
        // All $I lines ([VER:], [OPT:], [FIRMWARE:]...) have arrived.
        if (m_announcePending)
            announceFirmware();
        emit firmwareDetected(m_firmware);
    }

    if (m_settingsDirty) {
        m_settingsDirty = false;
        emit settingsChanged();
    }

    const bool fromJob = p.jobIndex >= 0 && m_jobState != JobState::Idle;
    if (isError && p.silent) {
        // An internal query was refused (e.g. error 8, machine not idle): retry later.
        if (p.text == "$I" || p.text == "$$")
            m_initPending = true;
        pump();
        return;
    }
    if (isError) {
        const QString desc = GrblStrings::error(errorCode);
        const QString cmd = QString::fromLatin1(p.text);
        const int srcLine = fromJob ? m_job.lines.at(p.jobIndex).sourceLine : -1;
        if (fromJob)
            emit message(MessageKind::Error, tr("error:%1 - %2 [line %3: %4]").arg(errorCode).arg(desc).arg(srcLine + 1).arg(cmd));
        else
            emit message(MessageKind::Error, tr("error:%1 - %2 [%3]").arg(errorCode).arg(desc, cmd));

        if (fromJob)
            ++m_jobErrors;
        if (fromJob && (m_jobState == JobState::Running || m_jobState == JobState::Paused)) {
            // Stop feeding the controller and hold motion so the operator can decide.
            if (m_jobState == JobState::Running) {
                writeRaw("!");
                m_pauseClock.restart();
            }
            m_pausedForError = true;
            m_transitionClock.restart();
            setJobState(JobState::Paused);
        }
        emit commandError(errorCode, desc, cmd, srcLine);
    }

    if (fromJob) {
        ++m_jobAcked;
        emit jobProgress(m_jobAcked, int(m_job.lines.size()), m_job.lines.at(p.jobIndex).sourceLine);
        if (m_jobAcked >= m_job.lines.size()) {
            m_waitForIdle = true;
            m_idleReports = 0;
        }
    }
    pump();
}

// ---------------------------------------------------------------------------
// Sending
// ---------------------------------------------------------------------------

void GrblController::writeRaw(const QByteArray &bytes)
{
    if (m_device && m_device->isOpen())
        m_device->write(bytes);
}

void GrblController::enqueue(const QString &line, bool front)
{
    const QString s = stripGCodeComments(line);
    if (s.isEmpty())
        return;
    Pending p;
    p.text = s.toLatin1();
    p.exclusive = isSystemCommand(p.text);
    if (front)
        m_queue.prepend(p);
    else
        m_queue.enqueue(p);
}

void GrblController::pump()
{
    if (m_connection != Connection::Connected || m_awaitingReset)
        return;

    const int rx = m_firmware.rxBufferSize > 0 ? m_firmware.rxBufferSize : 128;
    const int limit = rx - 1;

    for (;;) {
        if (m_exclusiveInFlight)
            return;

        Pending next;
        bool fromQueue = false;
        if (!m_queue.isEmpty()) {
            next = m_queue.head();
            fromQueue = true;
        } else if (m_jobState == JobState::Running && !m_pausedForError && m_jobNext < m_job.lines.size()) {
            next.text = m_job.lines.at(m_jobNext).text;
            next.jobIndex = m_jobNext;
            next.exclusive = isSystemCommand(next.text);
        } else {
            return;
        }

        if (next.exclusive && !m_inFlight.isEmpty())
            return; // let the buffer drain first
        const int size = int(next.text.size()) + 1;
        if (!m_inFlight.isEmpty() && m_inFlightBytes + size > limit)
            return;

        if (fromQueue)
            m_queue.dequeue();
        else
            ++m_jobNext;

        writeRaw(next.text + '\n');
        m_inFlight.enqueue(next);
        m_inFlightBytes += size;
        if (next.exclusive)
            m_exclusiveInFlight = true;
        if (next.jobIndex < 0 && !next.silent)
            emit message(MessageKind::Sent, QString::fromLatin1(next.text));
    }
}

void GrblController::sendCommand(const QString &text)
{
    if (m_connection != Connection::Connected) {
        emit message(MessageKind::Error, tr("Not connected"));
        return;
    }
    if (m_jobState != JobState::Idle) {
        emit message(MessageKind::Warning, tr("A job is running - stop it before sending commands"));
        return;
    }
    bool refreshModals = false;
    const int maxLen = (m_firmware.rxBufferSize > 0 ? m_firmware.rxBufferSize : 128) - 2;
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        const QString s = stripGCodeComments(line);
        if (s.isEmpty())
            continue;
        if (s.size() > maxLen) {
            emit message(MessageKind::Error, tr("Command too long for the controller's buffer (%1 > %2 characters): %3")
                                                 .arg(s.size()).arg(maxLen).arg(s.left(40)));
            continue;
        }
        if (s.startsWith(QLatin1String("$J="), Qt::CaseInsensitive))
            m_jogCancelPending = false; // a new jog after a cancel must not be cancelled
        enqueue(s);
        refreshModals = refreshModals || changesModalState(s);
    }
    if (refreshModals)
        m_queue.enqueue({QByteArrayLiteral("$G"), -1, true, true});
    pump();
}

void GrblController::query(const QString &command, QObject *context, QueryCallback callback)
{
    const QString s = stripGCodeComments(command);
    if (m_connection != Connection::Connected || s.isEmpty()) {
        QTimer::singleShot(0, context ? context : this, [callback] { callback(false, -1, {}); });
        return;
    }
    Pending p;
    p.text = s.toLatin1();
    p.exclusive = true;
    p.silent = true;
    p.queryId = m_nextQueryId++;
    m_queries.insert(p.queryId, {QPointer<QObject>(context ? context : this), std::move(callback)});
    m_queue.enqueue(p);
    pump();
}

void GrblController::sendRealtime(char byte)
{
    writeRaw(QByteArray(1, byte));
}

void GrblController::softReset()
{
    if (!m_device)
        return;
    writeRaw(QByteArray(1, kCtrlX));
    emit message(MessageKind::Sent, tr("[Soft reset]"));
    // Discard local state now; don't send anything until the controller
    // reports in again (welcome message), or the fallback timer expires.
    if (m_jobState != JobState::Idle)
        finishJob(false, tr("Soft reset"));
    controllerWasReset();
    m_awaitingReset = true;
    m_resetTimer.start();
}

void GrblController::unlock()
{
    sendCommand(QStringLiteral("$X"));
}

void GrblController::home()
{
    sendCommand(QStringLiteral("$H"));
}

void GrblController::feedHold()
{
    writeRaw("!");
}

void GrblController::cycleStart()
{
    writeRaw("~");
}

void GrblController::setWorkZero(const QString &axes)
{
    QString cmd = QStringLiteral("G10 L20 P0");
    for (const QChar a : axes)
        cmd += QLatin1Char(' ') + a.toUpper() + QLatin1Char('0');
    sendCommand(cmd);
}

void GrblController::setWorkPosition(QChar axis, double value)
{
    sendCommand(QStringLiteral("G10 L20 P0 %1%2").arg(axis.toUpper()).arg(fmt(value)));
}

void GrblController::gotoWorkZero(const QString &axes)
{
    QString cmd = QStringLiteral("G90 G0");
    for (const QChar a : axes)
        cmd += QLatin1Char(' ') + a.toUpper() + QLatin1Char('0');
    sendCommand(cmd);
}

// ---------------------------------------------------------------------------
// Jogging
// ---------------------------------------------------------------------------

void GrblController::jog(double dx, double dy, double dz, double da, double feed)
{
    QString cmd = QStringLiteral("$J=G91 G21");
    const double d[4] = {dx, dy, dz, da};
    const char letters[4] = {'X', 'Y', 'Z', 'A'};
    bool any = false;
    for (int i = 0; i < 4; ++i) {
        if (d[i] != 0) {
            cmd += QStringLiteral(" %1%2").arg(QLatin1Char(letters[i])).arg(fmt(d[i]));
            any = true;
        }
    }
    if (!any)
        return;
    cmd += QStringLiteral(" F%1").arg(fmt(feed));
    sendCommand(cmd);
}

void GrblController::jogContinuous(QChar axis, int dir, double feed)
{
    static const QString letters = QStringLiteral("XYZA");
    const int idx = letters.indexOf(axis.toUpper());
    if (idx < 0)
        return;
    std::array<int, 4> dirs{0, 0, 0, 0};
    dirs[idx] = dir > 0 ? 1 : -1;
    jogContinuous(dirs, feed);
}

void GrblController::jogContinuous(const std::array<int, 4> &dirs, double feed)
{
    static const char letters[4] = {'X', 'Y', 'Z', 'A'};
    if (m_settings.isEmpty()) {
        emit message(MessageKind::Warning, tr("Continuous jog is unavailable until the controller settings have been read"));
        return;
    }
    const bool softLimits = setting(20, 0) != 0;
    const int homingDirMask = int(setting(23, 0));
    // Grbl's machine space is [-travel, 0] unless "force set origin" is on
    // (OPT 'Z', or grblHAL $22 bit 3), in which case axes that home in the
    // negative direction ($23 bit set) use [0, travel].
    const bool forceOrigin = m_firmware.options.contains(QLatin1Char('Z'))
        || (m_firmware.platform == QLatin1String("grblHAL") && (int(setting(22, 0)) & 0x08));

    double reach = 1e9;
    for (int i = 0; i < 4; ++i) {
        if (dirs[i] == 0)
            continue;
        const double travel = setting(130 + i, 0);
        double d;
        if (softLimits && travel > 0) {
            // Stay inside machine travel so Grbl doesn't reject the jog (error 15).
            const double pos = m_status.mpos[i];
            const double margin = 0.1;
            const bool positiveSpace = forceOrigin && (homingDirMask & (1 << i));
            const double lo = positiveSpace ? margin : -travel + margin;
            const double hi = positiveSpace ? travel - margin : -margin;
            d = dirs[i] > 0 ? hi - pos : pos - lo;
        } else {
            d = std::max(travel, 1000.0);
        }
        reach = std::min(reach, d);
    }
    if (reach >= 1e9)
        return;
    if (reach <= 0.01) {
        emit message(MessageKind::Warning, tr("Already at the soft limit in that direction"));
        return;
    }

    // Same distance on every axis keeps diagonal jogs at 45 degrees.
    QString cmd = QStringLiteral("$J=G91 G21");
    for (int i = 0; i < 4; ++i) {
        if (dirs[i] != 0)
            cmd += QStringLiteral(" %1%2").arg(QLatin1Char(letters[i])).arg(fmt(dirs[i] * reach));
    }
    cmd += QStringLiteral(" F%1").arg(fmt(feed));
    m_continuousJog = true;
    sendCommand(cmd);
}

void GrblController::jogCancel()
{
    // Drop jogs that haven't been sent yet, then cancel the active one.
    for (int i = int(m_queue.size()) - 1; i >= 0; --i) {
        if (m_queue.at(i).text.startsWith("$J="))
            m_queue.removeAt(i);
    }
    writeRaw(QByteArray(1, kJogCancel));
    m_continuousJog = false;
    // A jog still on its way is cancelled once it starts (see handleOk /
    // handleStatusReport).
    m_jogCancelPending = true;
}

// ---------------------------------------------------------------------------
// Overrides
// ---------------------------------------------------------------------------

void GrblController::queueOverrideBytes(int current, int target, char reset, char plus10, char minus10, char plus1, char minus1)
{
    if (target == 100) {
        m_overrideBytes.enqueue(reset);
    } else {
        const int delta = target - current;
        const int tens = std::abs(delta) / 10;
        const int ones = std::abs(delta) % 10;
        for (int i = 0; i < tens; ++i)
            m_overrideBytes.enqueue(delta > 0 ? plus10 : minus10);
        for (int i = 0; i < ones; ++i)
            m_overrideBytes.enqueue(delta > 0 ? plus1 : minus1);
    }
    if (!m_overrideTimer.isActive()) {
        m_overrideTimer.start();
        // Send the first byte right away.
        if (!m_overrideBytes.isEmpty()) {
            writeRaw(QByteArray(1, m_overrideBytes.dequeue()));
            m_lastOverrideByte.restart();
        }
    }
}

void GrblController::setFeedOverride(int percent)
{
    if (m_connection != Connection::Connected)
        return;
    percent = std::clamp(percent, 10, 200);
    if (percent != m_feedOvTarget)
        m_overrideRetries = 0;
    m_feedOvTarget = percent;
    if (percent == m_feedOvAssumed)
        return;
    queueOverrideBytes(m_feedOvAssumed, percent, char(0x90), char(0x91), char(0x92), char(0x93), char(0x94));
    m_feedOvAssumed = percent;
}

void GrblController::setSpindleOverride(int percent)
{
    if (m_connection != Connection::Connected)
        return;
    percent = std::clamp(percent, 10, 200);
    if (percent != m_spindleOvTarget)
        m_overrideRetries = 0;
    m_spindleOvTarget = percent;
    if (percent == m_spindleOvAssumed)
        return;
    queueOverrideBytes(m_spindleOvAssumed, percent, char(0x99), char(0x9A), char(0x9B), char(0x9C), char(0x9D));
    m_spindleOvAssumed = percent;
}

void GrblController::setRapidOverride(int percent)
{
    if (m_connection != Connection::Connected)
        return;
    if (percent >= 100)
        writeRaw(QByteArray(1, char(0x95)));
    else if (percent >= 50)
        writeRaw(QByteArray(1, char(0x96)));
    else
        writeRaw(QByteArray(1, char(0x97)));
}

// ---------------------------------------------------------------------------
// Jobs
// ---------------------------------------------------------------------------

bool GrblController::startJob(const GCodeJob &job)
{
    if (m_connection != Connection::Connected) {
        emit message(MessageKind::Error, tr("Not connected"));
        return false;
    }
    if (m_jobState != JobState::Idle) {
        emit message(MessageKind::Error, tr("A job is already running"));
        return false;
    }
    if (job.isEmpty()) {
        emit message(MessageKind::Error, tr("The file contains no G-code to send"));
        return false;
    }
    if (m_status.state != QLatin1String("Idle")) {
        emit message(MessageKind::Error, tr("The machine must be Idle to start a job (it is %1)").arg(m_status.state));
        return false;
    }

    GCodeJob prepared = job;
    const int rx = m_firmware.rxBufferSize > 0 ? m_firmware.rxBufferSize : 128;
    const QVector<int> tooLong = fitJobToBuffer(prepared, rx);
    if (!tooLong.isEmpty()) {
        const auto &l = prepared.lines.at(tooLong.first());
        emit message(MessageKind::Error,
                     tr("%n line(s) are too long for the controller's %1 byte buffer, e.g. line %2: %3", nullptr, int(tooLong.size()))
                         .arg(rx).arg(l.sourceLine + 1).arg(QString::fromLatin1(l.text.left(60))));
        return false;
    }

    m_job = prepared;
    m_jobNext = 0;
    m_jobAcked = 0;
    m_jobPausedMs = 0;
    m_pausedForError = false;
    m_waitForIdle = false;
    m_idleReports = 0;
    m_jobErrors = 0;
    m_jobClock.start();
    m_transitionClock.restart();
    setJobState(JobState::Running);
    if (m_job.announce)
        emit message(MessageKind::Info, tr("Job started: %1 (%n line(s))", nullptr, int(m_job.lines.size())).arg(m_job.fileName));
    emit jobProgress(0, int(m_job.lines.size()), -1);
    pump();
    return true;
}

void GrblController::pauseJob()
{
    if (m_jobState != JobState::Running)
        return;
    writeRaw("!");
    m_resumePending = false;
    m_pauseClock.restart();
    m_transitionClock.restart();
    setJobState(JobState::Paused);
}

void GrblController::resumeJob()
{
    if (m_jobState != JobState::Paused)
        return;
    // Grbl ignores cycle start until the hold has completed (Hold:0), so a
    // resume during deceleration is sent once the machine has stopped.
    // A hold sent moments ago may not be visible in the status yet.
    const bool recentHold = m_transitionClock.isValid() && m_transitionClock.elapsed() < kTransitionGraceMs;
    if ((m_status.state == QLatin1String("Hold") && m_status.subState != 0) || recentHold)
        m_resumePending = true;
    else
        writeRaw("~");
    if (m_pauseClock.isValid())
        m_jobPausedMs += m_pauseClock.elapsed();
    m_pausedForError = false;
    m_transitionClock.restart();
    setJobState(JobState::Running);
    pump();
}

void GrblController::stopJob()
{
    if (m_jobState == JobState::Idle || m_jobState == JobState::Stopping)
        return;
    // Feed hold first so the reset doesn't happen mid-motion (which would lose
    // position and raise an alarm), then reset once the machine has stopped.
    writeRaw("!");
    m_resumePending = false;
    m_transitionClock.restart();
    setJobState(JobState::Stopping);
    m_stopTimer.start();
}

void GrblController::finishJob(bool completed, QString reason)
{
    if (m_jobState == JobState::Idle)
        return;
    m_lastJobReachedEnd = completed;
    m_lastJobErrors = m_jobErrors;
    if (completed && m_jobErrors > 0) {
        completed = false;
        reason = tr("Finished, but %n line(s) were rejected by the controller", nullptr, m_jobErrors);
    }
    const qint64 elapsed = jobElapsedMs();
    // Lines still in flight are no longer part of a job.
    for (Pending &p : m_inFlight)
        p.jobIndex = -1;
    m_stopTimer.stop();
    m_waitForIdle = false;
    m_pausedForError = false;
    m_resumePending = false;
    m_jobClock.invalidate();
    setJobState(JobState::Idle);
    if (completed) {
        if (m_job.announce)
            emit message(MessageKind::Success, tr("Job completed in %1").arg(QTime::fromMSecsSinceStartOfDay(int(elapsed)).toString(QStringLiteral("HH:mm:ss"))));
    } else
        emit message(MessageKind::Warning, tr("Job ended: %1").arg(reason));
    emit jobFinished(completed, reason, elapsed);
    if (completed && m_connection == Connection::Connected) {
        m_queue.enqueue({QByteArrayLiteral("$G"), -1, true, true});
        pump();
    }
}

void GrblController::setJobState(JobState s)
{
    if (m_jobState == s)
        return;
    m_jobState = s;
    emit jobStateChanged(s);
}

int GrblController::jobSourceLineAcked() const
{
    if (m_jobAcked <= 0 || m_jobAcked > m_job.lines.size())
        return -1;
    return m_job.lines.at(m_jobAcked - 1).sourceLine;
}

qint64 GrblController::jobElapsedMs() const
{
    if (!m_jobClock.isValid())
        return 0;
    qint64 paused = m_jobPausedMs;
    if (m_jobState == JobState::Paused && m_pauseClock.isValid())
        paused += m_pauseClock.elapsed();
    return std::max<qint64>(0, m_jobClock.elapsed() - paused);
}
