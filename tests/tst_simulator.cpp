// Integration tests that drive the real grblHAL firmware via grblHAL_sim.
//
//   GRBLHAL_SIM=/path/to/grblHAL_sim ctest --output-on-failure
//
// Skipped when GRBLHAL_SIM is not set.

#include "grblcontroller.h"
#include "jobrunner.h"
#include "settingsmodel.h"

#include <QProcess>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QtTest>

using Ctl = GrblController;

class TstSimulator : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void cleanup();

    void detectsFirmware();
    void manualCommandAndWorkZero();
    void streamsJobWithinBuffer();
    void jobErrorPausesThenStop();
    void pauseAndResume();
    void stopMidJobKeepsPosition();
    void continuousJogAndCancel();
    void incrementalJog();
    void feedOverride();
    void commandsBlockedDuringJob();
    void reconnectDoesNotResetMovingMachine();
    void quickTapContinuousJogStops();
    void resumeThenStopNoAlarm();
    void dwellDoesNotTripWatchdog();
    void errorOnLastLineNotCompleted();
    void disconnectStopsContinuousJog();
    void tooLongManualLineRejected();
    void queryCollectsReplies();
    void failedProbeStopsProgram();
    void toolChangePausesAndRestores();
    void startFromLine();
    void toolChangeTravelsHighEnough();
    void rejectedLineStillReachesToolChange();

private:
    bool waitFor(const std::function<bool()> &cond, int timeoutMs = 10000);
    void connectSim();
    bool idleAndSettled() const { return m_ctl->status().state == "Idle" && m_ctl->bytesInFlight() == 0; }

    QString m_sim;
    QTemporaryDir m_dir;
    QProcess *m_proc = nullptr;
    Ctl *m_ctl = nullptr;
    quint16 m_port = 0;
    QStringList m_log;
    int m_maxInFlight = 0;
};

void TstSimulator::initTestCase()
{
    m_sim = qEnvironmentVariable("GRBLHAL_SIM");
    if (m_sim.isEmpty())
        QSKIP("GRBLHAL_SIM not set");
    QVERIFY2(QFileInfo(m_sim).isExecutable(), qPrintable(m_sim));
    QVERIFY(m_dir.isValid());
}

bool TstSimulator::waitFor(const std::function<bool()> &cond, int timeoutMs)
{
    QElapsedTimer t;
    t.start();
    while (!cond()) {
        if (t.elapsed() > timeoutMs)
            return false;
        QTest::qWait(20);
    }
    return true;
}

void TstSimulator::init()
{
    // Fresh simulator (and settings) for every test.
    QFile::remove(m_dir.filePath("EEPROM.DAT"));
    QTcpServer probe;
    QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
    m_port = probe.serverPort();
    probe.close();

    m_proc = new QProcess(this);
    m_proc->setWorkingDirectory(m_dir.path());
    m_proc->setProgram(m_sim);
    m_proc->setArguments({"-n", "-p", QString::number(m_port), "-s", "/dev/null", "-b", "/dev/null"});
    m_proc->setStandardOutputFile(QProcess::nullDevice());
    m_proc->setStandardErrorFile(QProcess::nullDevice());
    m_proc->start();
    QVERIFY(m_proc->waitForStarted());
    QTest::qWait(300);

    m_ctl = new Ctl(this);
    m_log.clear();
    m_maxInFlight = 0;
    connect(m_ctl, &Ctl::message, this, [this](Ctl::MessageKind k, const QString &t) {
        m_log << QStringLiteral("%1: %2").arg(int(k)).arg(t);
    });
    connect(m_ctl, &Ctl::statusChanged, this, [this] { m_maxInFlight = std::max(m_maxInFlight, m_ctl->bytesInFlight()); });
    connect(m_ctl, &Ctl::jobProgress, this, [this] { m_maxInFlight = std::max(m_maxInFlight, m_ctl->bytesInFlight()); });
}

void TstSimulator::cleanup()
{
    if (QTest::currentTestFailed())
        qWarning().noquote() << "Controller log:\n" << m_log.join('\n');
    delete m_ctl;
    m_ctl = nullptr;
    if (m_proc) {
        m_proc->kill();
        m_proc->waitForFinished(2000);
        delete m_proc;
        m_proc = nullptr;
    }
}

void TstSimulator::connectSim()
{
    // The simulator's telnet server may need a moment; retry a few times.
    for (int attempt = 0; attempt < 5; ++attempt) {
        m_ctl->connectTcp("127.0.0.1", m_port);
        if (waitFor([this] { return m_ctl->isReady(); }, 4000))
            break;
        QTest::qWait(300);
    }
    QVERIFY2(m_ctl->isReady(), qPrintable(m_log.join('\n')));
    // Wait until $I/$$/$G have been answered and we've seen a status report.
    QVERIFY(waitFor([this] { return m_ctl->firmware().rxBufferSize > 0 && !m_ctl->settings().isEmpty()
                                    && m_ctl->status().state == "Idle" && m_ctl->bytesInFlight() == 0; }));
}

void TstSimulator::detectsFirmware()
{
    connectSim();
    QCOMPARE(m_ctl->firmware().platform, QStringLiteral("grblHAL"));
    QVERIFY(m_ctl->firmware().version.startsWith("1.1"));
    QVERIFY(m_ctl->firmware().rxBufferSize >= 128);
    QVERIFY(m_ctl->settings().contains(110));
    QVERIFY(!m_ctl->modalState().isEmpty());
    QCOMPARE(m_ctl->firmware().axisLetters, QStringLiteral("XYZ"));
}

void TstSimulator::manualCommandAndWorkZero()
{
    connectSim();
    m_ctl->sendCommand("G0 X5 Y3 Z-2");
    QVERIFY(waitFor([this] { auto &s = m_ctl->status(); return s.state == "Idle" && qFuzzyCompare(s.mpos[0], 5.0) && qFuzzyCompare(s.mpos[2], -2.0); }));
    m_ctl->setWorkZero("XYZ");
    QVERIFY(waitFor([this] { auto &s = m_ctl->status(); return std::fabs(s.wpos[0]) < 1e-6 && qFuzzyCompare(s.wco[0], 5.0); }));
    m_ctl->setWorkPosition('X', 10);
    QVERIFY(waitFor([this] { return qFuzzyCompare(m_ctl->status().wpos[0], 10.0); }));
    m_ctl->gotoWorkZero("X");
    QVERIFY(waitFor([this] { auto &s = m_ctl->status(); return s.state == "Idle" && std::fabs(s.wpos[0]) < 1e-6; }));
    QVERIFY(qFuzzyCompare(m_ctl->status().mpos[0], -5.0));
}

void TstSimulator::streamsJobWithinBuffer()
{
    connectSim();
    // Simulator defaults are 500 mm/min and 10 mm/s^2; speed it up. These are
    // '$' commands, so they also exercise the one-at-a-time send path.
    m_ctl->sendCommand("$110=6000\n$111=6000\n$120=1000\n$121=1000\n$$");
    QVERIFY(waitFor([this] { return m_ctl->bytesInFlight() == 0 && m_ctl->setting(121, 0) == 1000; }));
    QStringList src = {"; test job", "G21 G90", "G0 X0 Y0", "G1 F6000"};
    for (int i = 0; i < 400; ++i)
        src << QStringLiteral("G1 X%1 Y%2 (step %3)").arg((i % 20) * 0.5).arg((i / 20) * 0.5).arg(i);
    src << "G0 X1.5 Y2.5" << "M5";
    const GCodeJob job = prepareJob(src, "stream.nc");

    QSignalSpy finished(m_ctl, &Ctl::jobFinished);
    QSignalSpy progress(m_ctl, &Ctl::jobProgress);
    QVERIFY(m_ctl->startJob(job));
    QCOMPARE(m_ctl->jobState(), Ctl::JobState::Running);
    QVERIFY(waitFor([&] { return finished.count() == 1; }, 60000));
    QCOMPARE(finished.at(0).at(0).toBool(), true);
    QCOMPARE(m_ctl->jobState(), Ctl::JobState::Idle);
    QCOMPARE(m_ctl->jobLinesAcked(), int(job.lines.size()));
    QCOMPARE(progress.last().at(2).toInt(), int(src.size()) - 1); // last source line
    // Character counting kept several lines in flight but never overflowed.
    QVERIFY2(m_maxInFlight > 40, qPrintable(QString::number(m_maxInFlight)));
    QVERIFY(m_maxInFlight <= m_ctl->firmware().rxBufferSize - 1);
    QVERIFY(waitFor([this] { auto &s = m_ctl->status(); return qFuzzyCompare(s.wpos[0], 1.5) && qFuzzyCompare(s.wpos[1], 2.5); }));
}

void TstSimulator::jobErrorPausesThenStop()
{
    connectSim();
    // G1 without a feed rate is error 22 in a fresh controller.
    const GCodeJob job = prepareJob({"G21 G90", "G0 X1", "G1 X5", "G0 X2", "G0 X3"}, "err.nc");
    QSignalSpy errors(m_ctl, &Ctl::commandError);
    QSignalSpy finished(m_ctl, &Ctl::jobFinished);
    QVERIFY(m_ctl->startJob(job));
    QVERIFY(waitFor([&] { return errors.count() >= 1; }));
    QCOMPARE(errors.at(0).at(0).toInt(), 22);
    QCOMPARE(errors.at(0).at(3).toInt(), 2); // source line index of "G1 X5"
    QCOMPARE(m_ctl->jobState(), Ctl::JobState::Paused);
    m_ctl->stopJob();
    QVERIFY(waitFor([&] { return finished.count() == 1; }));
    QCOMPARE(finished.at(0).at(0).toBool(), false);
    // After the stop/reset the controller is usable again.
    QVERIFY(waitFor([this] { return m_ctl->status().state == "Idle" && m_ctl->bytesInFlight() == 0; }));
    m_ctl->sendCommand("G0 X0");
    QVERIFY(waitFor([this] { return std::fabs(m_ctl->status().mpos[0]) < 1e-6 && m_ctl->status().state == "Idle"; }));
}

void TstSimulator::pauseAndResume()
{
    connectSim();
    const GCodeJob job = prepareJob({"G21 G90 G1 F300", "X10", "X0"}, "pause.nc");
    QSignalSpy finished(m_ctl, &Ctl::jobFinished);
    QVERIFY(m_ctl->startJob(job));
    QVERIFY(waitFor([this] { return m_ctl->status().state == "Run" && m_ctl->status().mpos[0] > 0.5; }));
    m_ctl->pauseJob();
    QCOMPARE(m_ctl->jobState(), Ctl::JobState::Paused);
    QVERIFY(waitFor([this] { return m_ctl->status().state == "Hold" && m_ctl->status().subState == 0; }));
    const double held = m_ctl->status().mpos[0];
    QTest::qWait(800);
    QCOMPARE(m_ctl->status().mpos[0], held);           // really stopped
    QCOMPARE(m_ctl->jobState(), Ctl::JobState::Paused); // and not auto-resumed
    m_ctl->resumeJob();
    QVERIFY(waitFor([&] { return finished.count() == 1; }, 20000));
    QVERIFY(finished.at(0).at(0).toBool());
}

void TstSimulator::stopMidJobKeepsPosition()
{
    connectSim();
    const GCodeJob job = prepareJob({"G21 G90 G1 F600", "X20", "X0"}, "stop.nc");
    QSignalSpy finished(m_ctl, &Ctl::jobFinished);
    QSignalSpy alarms(m_ctl, &Ctl::alarm);
    QVERIFY(m_ctl->startJob(job));
    QVERIFY(waitFor([this] { return m_ctl->status().mpos[0] > 1.0; }));
    m_ctl->stopJob();
    QVERIFY(waitFor([&] { return finished.count() == 1; }));
    QCOMPARE(finished.at(0).at(1).toString(), QStringLiteral("Stopped by user"));
    QVERIFY(waitFor([this] { return m_ctl->status().state == "Idle"; }));
    // Feed hold before reset means no "reset while in motion" alarm.
    QCOMPARE(alarms.count(), 0);
    QVERIFY(m_ctl->status().mpos[0] > 1.0 && m_ctl->status().mpos[0] < 20.0);
}

void TstSimulator::continuousJogAndCancel()
{
    connectSim();
    m_ctl->jogContinuous('Y', +1, 1200);
    QVERIFY(waitFor([this] { return m_ctl->status().state == "Jog" && m_ctl->status().mpos[1] > 1.0; }));
    m_ctl->jogCancel();
    QVERIFY(waitFor([this] { return m_ctl->status().state == "Idle"; }));
    const double y = m_ctl->status().mpos[1];
    QVERIFY(y > 1.0 && y < 100.0);
    QTest::qWait(400);
    QCOMPARE(m_ctl->status().mpos[1], y);
}

void TstSimulator::incrementalJog()
{
    connectSim();
    m_ctl->jog(1, -2, 0.5, 0, 2000);
    m_ctl->jog(1, 0, 0, 0, 2000);
    QVERIFY(waitFor([this] { auto &s = m_ctl->status(); return s.state == "Idle" && qFuzzyCompare(s.mpos[0], 2.0)
                                                            && qFuzzyCompare(s.mpos[1], -2.0) && qFuzzyCompare(s.mpos[2], 0.5); }));
}

void TstSimulator::feedOverride()
{
    connectSim();
    m_ctl->setFeedOverride(137);
    QVERIFY(waitFor([this] { return m_ctl->status().feedOverride == 137; }));
    m_ctl->setFeedOverride(42);
    QVERIFY(waitFor([this] { return m_ctl->status().feedOverride == 42; }));
    m_ctl->setFeedOverride(100);
    QVERIFY(waitFor([this] { return m_ctl->status().feedOverride == 100; }));
    m_ctl->setSpindleOverride(80);
    QVERIFY(waitFor([this] { return m_ctl->status().spindleOverride == 80; }));
    m_ctl->setRapidOverride(25);
    QVERIFY(waitFor([this] { return m_ctl->status().rapidOverride == 25; }));
}

void TstSimulator::commandsBlockedDuringJob()
{
    connectSim();
    const GCodeJob job = prepareJob({"G21 G90 G1 F600", "X5", "X0"}, "block.nc");
    QSignalSpy finished(m_ctl, &Ctl::jobFinished);
    QVERIFY(m_ctl->startJob(job));
    m_ctl->sendCommand("G0 Z10");
    QVERIFY(m_log.last().contains("job is running"));
    QVERIFY(waitFor([&] { return finished.count() == 1; }, 20000));
    QVERIFY(std::fabs(m_ctl->status().mpos[2]) < 1e-6);
}

void TstSimulator::reconnectDoesNotResetMovingMachine()
{
    connectSim();
    m_ctl->sendCommand("G21 G90 G1 X40 F300");
    QVERIFY(waitFor([this] { return m_ctl->status().state == "Run" && m_ctl->status().mpos[0] > 0.5; }));
    m_ctl->disconnectFromController();
    QTest::qWait(300);

    QSignalSpy alarms(m_ctl, &Ctl::alarm);
    m_log.clear();
    connectSim(); // waits for Idle, i.e. the move finished normally
    QCOMPARE(alarms.count(), 0);
    QVERIFY(m_log.join('\n').contains("not reset"));
    QVERIFY(!m_log.join('\n').contains("soft reset"));
    QVERIFY(m_log.join('\n').contains("Detected grblHAL"));
    QVERIFY(qFuzzyCompare(m_ctl->status().mpos[0], 40.0)); // the move completed
    QCOMPARE(m_ctl->firmware().platform, QStringLiteral("grblHAL"));
}

void TstSimulator::quickTapContinuousJogStops()
{
    connectSim();
    // Press and release before the jog has even started executing.
    m_ctl->jogContinuous('X', +1, 500);
    m_ctl->jogCancel();
    QTest::qWait(1500);
    QVERIFY(waitFor([this] { return m_ctl->status().state == "Idle"; }, 3000));
    const double x = m_ctl->status().mpos[0];
    QVERIFY2(x < 5.0, qPrintable(QString::number(x)));
    QTest::qWait(500);
    QCOMPARE(m_ctl->status().mpos[0], x);
}

void TstSimulator::resumeThenStopNoAlarm()
{
    connectSim();
    const GCodeJob job = prepareJob({"G21 G90 G1 F400", "X20", "X0"}, "rs.nc");
    QSignalSpy finished(m_ctl, &Ctl::jobFinished);
    QSignalSpy alarms(m_ctl, &Ctl::alarm);
    QVERIFY(m_ctl->startJob(job));
    QVERIFY(waitFor([this] { return m_ctl->status().mpos[0] > 1.0; }));
    m_ctl->pauseJob();
    QVERIFY(waitFor([this] { return m_ctl->status().state == "Hold" && m_ctl->status().subState == 0; }));
    m_ctl->resumeJob();
    QTest::qWait(150); // machine is accelerating again
    m_ctl->stopJob();
    QVERIFY(waitFor([&] { return finished.count() == 1; }));
    QVERIFY(waitFor([this] { return m_ctl->status().state == "Idle"; }));
    QCOMPARE(alarms.count(), 0);
}

void TstSimulator::dwellDoesNotTripWatchdog()
{
    connectSim();
    const GCodeJob job = prepareJob({"G21 G90", "G4 P3", "G0 X1", "G0 X2"}, "dwell.nc");
    QSignalSpy finished(m_ctl, &Ctl::jobFinished);
    QVERIFY(m_ctl->startJob(job));
    QVERIFY(waitFor([&] { return finished.count() == 1; }, 15000));
    QVERIFY(finished.at(0).at(0).toBool());
    QVERIFY(!m_log.join('\n').contains("Lost a reply"));
}

void TstSimulator::errorOnLastLineNotCompleted()
{
    connectSim();
    const GCodeJob job = prepareJob({"G21 G90", "G0 X1", "G1 X5"}, "lasterr.nc"); // no feed -> error 22
    QSignalSpy finished(m_ctl, &Ctl::jobFinished);
    QSignalSpy errors(m_ctl, &Ctl::commandError);
    QVERIFY(m_ctl->startJob(job));
    QVERIFY(waitFor([&] { return errors.count() == 1; }));
    m_ctl->resumeJob();
    QVERIFY(waitFor([&] { return finished.count() == 1; }));
    QCOMPARE(finished.at(0).at(0).toBool(), false);
    QVERIFY(finished.at(0).at(1).toString().contains("rejected"));
}

void TstSimulator::disconnectStopsContinuousJog()
{
    connectSim();
    m_ctl->jogContinuous('X', +1, 600);
    QVERIFY(waitFor([this] { return m_ctl->status().state == "Jog" && m_ctl->status().mpos[0] > 1.0; }));
    m_ctl->disconnectFromController();
    QTest::qWait(1500);
    connectSim(); // requires Idle
    const double x = m_ctl->status().mpos[0];
    QVERIFY2(x < 30.0, qPrintable(QString::number(x)));
}

void TstSimulator::tooLongManualLineRejected()
{
    connectSim();
    const QString longLine = "G0" + QString(" ").repeated(m_ctl->firmware().rxBufferSize) + "X1";
    // Whitespace isn't stripped for manual lines, so this exceeds the buffer.
    m_ctl->sendCommand(longLine);
    QVERIFY(m_log.last().contains("too long"));
    m_ctl->sendCommand("G0 X2");
    QVERIFY(waitFor([this] { return qFuzzyCompare(m_ctl->status().mpos[0], 2.0) && m_ctl->status().state == "Idle"; }));
}


void TstSimulator::queryCollectsReplies()
{
    connectSim();
    const int sentBefore = int(m_log.filter(QRegularExpression("^0: ")).size());
    QStringList es, gc, bad;
    bool esOk = false, gcOk = false, badOk = true;
    int badCode = 0;
    m_ctl->query("$ES", this, [&](bool ok, int, const QStringList &l) { esOk = ok; es = l; });
    m_ctl->query("$G", this, [&](bool ok, int, const QStringList &l) { gcOk = ok; gc = l; });
    m_ctl->query("$999=1", this, [&](bool ok, int code, const QStringList &l) { badOk = ok; badCode = code; bad = l; });
    QVERIFY(waitFor([&] { return !badOk || badCode != 0; }));
    QVERIFY(esOk);
    QVERIFY(gcOk);
    const QVector<SettingDef> defs = SettingsModel::parseSettingDefs(es);
    QVERIFY2(defs.size() > 50, qPrintable(QString::number(defs.size())));
    QCOMPARE(gc.size(), 1);
    QVERIFY(gc.first().startsWith("[GC:"));
    QVERIFY(!badOk);
    QVERIFY(badCode > 0);
    // Queries are not echoed to the console.
    QCOMPARE(int(m_log.filter(QRegularExpression("^0: ")).size()), sentBefore);

    QStringList help;
    m_ctl->query("$ESH", this, [&](bool, int, const QStringList &l) { help = l; });
    QVERIFY(waitFor([&] { return !help.isEmpty(); }));
    QVector<SettingDef> withHelp = defs;
    SettingsModel::applySettingHelp(withHelp, help);
    QVERIFY(!withHelp.first().description.isEmpty());
}

void TstSimulator::failedProbeStopsProgram()
{
    connectSim();
    JobRunner runner(m_ctl);
    bool done = false, completed = true;
    QString reason;
    connect(&runner, &JobRunner::programFinished, this, [&](const QString &, bool c, const QString &r) {
        done = true;
        completed = c;
        reason = r;
    });
    QSignalSpy probe(m_ctl, &Ctl::probeResult);
    // The simulator's probe never triggers, so G38.2 fails with an alarm and
    // the offset after it must not be applied.
    QVERIFY(runner.runProgram("Probe Z", {"G21", "G10 L20 P0 Z0", "G38.2 Z-3 F600", "G10 L20 P0 Z9", "G0 Z5"}));
    QVERIFY(waitFor([&] { return done; }, 20000));
    QVERIFY(!completed);
    QVERIFY2(reason.contains("Alarm"), qPrintable(reason));
    QVERIFY(m_ctl->isAlarm());
    // grblHAL raises the alarm without a [PRB:...:0] report; if one comes it must say failure.
    for (const auto &args : probe)
        QCOMPARE(args.at(3).toBool(), false);
    // Work Z was zeroed at the start position and then moved down 3mm by the
    // probe: it must read about -3, not 9 - 3.
    QVERIFY(waitFor([this] { return std::abs(m_ctl->status().wpos[2] + 3) < 0.05; }, 3000));
}

void TstSimulator::toolChangePausesAndRestores()
{
    connectSim();
    JobRunner runner(m_ctl);
    int tool = -1;
    bool ready = false, finished = false, completed = false;
    connect(&runner, &JobRunner::toolChangeRequired, this, [&](int t, int) { tool = t; });
    connect(&runner, &JobRunner::toolChangeReady, this, [&] { ready = true; });
    connect(&runner, &JobRunner::fileFinished, this, [&](bool c, const QString &, qint64) {
        finished = true;
        completed = c;
    });

    const QStringList file = {
        "T1 M6 (first tool: no pause)", "G21 G90", "G0 Z5", "G0 X10 Y10", "M3 S1000", "G1 Z-1 F300",
        "G0 Z5", "T2 M6", "G0 X20 Y20", "G1 Z-1", "G0 Z5", "M30"};
    const int errorsBefore = int(m_log.filter("error:").size());
    QVERIFY(runner.startFile(prepareJob(file, "tc.nc")));
    QVERIFY(waitFor([&] { return ready; }, 20000));
    QCOMPARE(tool, 2);
    QVERIFY(runner.inToolChange());
    QCOMPARE(m_ctl->jobState(), Ctl::JobState::Idle);
    QVERIFY(std::abs(m_ctl->status().wpos[0] - 10) < 0.01);
    // Classic Grbl would have rejected the first M6; it must have been stripped.
    QVERIFY2(m_log.filter("error:").size() == errorsBefore, qPrintable(m_log.join('\n')));

    QVERIFY(waitFor([this] { return m_ctl->modalState().contains("M5"); }));
    // The operator moves the spindle away to change the tool, then re-zeroes Z
    // 2mm lower (a longer tool).
    m_ctl->sendCommand("$J=G91 G21 X30 Z10 F3000");
    QVERIFY(waitFor([this] { return m_ctl->status().state == "Idle" && m_ctl->bytesInFlight() == 0
                                    && std::abs(m_ctl->status().wpos[0] - 40) < 0.01; }));
    const double zBefore = m_ctl->status().wpos[2];
    m_ctl->setWorkPosition('Z', zBefore + 2);
    QVERIFY(waitFor([&] { return std::abs(m_ctl->status().wpos[2] - (zBefore + 2)) < 0.01; }));

    runner.continueAfterToolChange();
    QVERIFY(!runner.inToolChange());
    // The preamble returns to X10 Y10 and the saved work Z before cutting on.
    QVERIFY(waitFor([&] { return finished; }, 30000));
    QVERIFY2(completed, qPrintable(m_log.join('\n')));
    QVERIFY(std::abs(m_ctl->status().wpos[0] - 20) < 0.01);
    QVERIFY(std::abs(m_ctl->status().wpos[2] - 5) < 0.01);
}

void TstSimulator::startFromLine()
{
    connectSim();
    JobRunner runner(m_ctl);
    bool finished = false, completed = false;
    connect(&runner, &JobRunner::fileFinished, this, [&](bool c, const QString &, qint64) {
        finished = true;
        completed = c;
    });
    const GCodeJob job = prepareJob({"G21 G90", "G0 Z5", "G0 X1 Y1", "M3 S2000", "G1 Z-1 F400", "G1 X6", "G1 Y6", "G0 Z5"}, "r.nc");
    const ModalState st = scanModalState(job, 6); // resume at "G1 Y6"
    const QStringList pre = resumeFromLinePreamble(st, st.maxZ, 0.5);
    QVERIFY(runner.startFile(job, 6, pre));
    QCOMPARE(runner.fileLinesTotal(), 2);
    QVERIFY(waitFor([&] { return finished; }, 20000));
    QVERIFY(completed);
    QVERIFY(std::abs(m_ctl->status().wpos[0] - 6) < 0.01);
    QVERIFY(std::abs(m_ctl->status().wpos[1] - 6) < 0.01);
    QVERIFY(std::abs(m_ctl->status().wpos[2] - 5) < 0.01);
}

void TstSimulator::toolChangeTravelsHighEnough()
{
    connectSim();
    JobRunner runner(m_ctl);
    bool ready = false, finished = false, completed = false;
    connect(&runner, &JobRunner::toolChangeReady, this, [&] { ready = true; });
    connect(&runner, &JobRunner::fileFinished, this, [&](bool c, const QString &, qint64) {
        finished = true;
        completed = c;
    });
    QVERIFY(runner.startFile(prepareJob({"G21 G90", "G0 Z5", "G0 X10 Y10", "G1 Z-1 F600", "G0 Z5", "T2 M6", "G0 X12", "M30"}, "h.nc")));
    QVERIFY(waitFor([&] { return ready; }, 20000));

    // The operator moves away in X and fits a tool 20 mm longer, then sets Z
    // zero for it (here: the same spindle height now reads 20 mm lower).
    m_ctl->sendCommand("$J=G91 G21 X30 F3000");
    QVERIFY(waitFor([this] { return idleAndSettled() && std::abs(m_ctl->status().wpos[0] - 40) < 0.01; }));
    m_ctl->setWorkPosition('Z', m_ctl->status().wpos[2] - 20);
    QVERIFY(waitFor([this] { return idleAndSettled() && std::abs(m_ctl->status().wpos[2] + 15) < 0.01; }));
    const double wcoZ = m_ctl->status().mpos[2] - m_ctl->status().wpos[2];
    const double needed = 5 + wcoZ; // the job's Z5 clearance, measured with the new tool

    // While travelling back in X, the spindle must be at least that high.
    double lowestInTransit = 1e9;
    auto conn = connect(m_ctl, &Ctl::statusChanged, this, [&](const MachineStatus &st) {
        if (st.wpos[0] > 10.5 && st.wpos[0] < 39.5)
            lowestInTransit = std::min(lowestInTransit, st.mpos[2]);
    });
    runner.continueAfterToolChange();
    QVERIFY(waitFor([&] { return finished; }, 30000));
    disconnect(conn);
    QVERIFY(completed);
    QVERIFY2(lowestInTransit < 1e9, "no status seen while moving back");
    QVERIFY2(lowestInTransit >= needed - 0.01, qPrintable(QString("travelled at %1, needed %2").arg(lowestInTransit).arg(needed)));
}

void TstSimulator::rejectedLineStillReachesToolChange()
{
    connectSim();
    JobRunner runner(m_ctl);
    bool ready = false, finished = false, completed = true;
    QString reason;
    connect(&runner, &JobRunner::toolChangeReady, this, [&] { ready = true; });
    connect(&runner, &JobRunner::fileFinished, this, [&](bool c, const QString &r, qint64) {
        finished = true;
        completed = c;
        reason = r;
    });
    // The operator chooses Resume when a line is rejected.
    connect(m_ctl, &Ctl::commandError, this, [this](int, const QString &, const QString &, int line) {
        if (line >= 0)
            QTimer::singleShot(300, m_ctl, [this] { m_ctl->resumeJob(); });
    });
    QVERIFY(runner.startFile(prepareJob({"G21 G90", "G0 X1", "G5 X3", "G0 X2", "T2 M6", "G0 X4", "M30"}, "e.nc")));
    QVERIFY2(waitFor([&] { return ready || finished; }, 20000), qPrintable(m_log.join('\n')));
    QVERIFY2(ready && !finished, qPrintable(reason));
    runner.continueAfterToolChange();
    QVERIFY(waitFor([&] { return finished; }, 20000));
    QVERIFY(!completed);
    QVERIFY2(reason.contains("rejected"), qPrintable(reason));
    QVERIFY(std::abs(m_ctl->status().wpos[0] - 4) < 0.01); // the second section did run
}

QTEST_GUILESS_MAIN(TstSimulator)
#include "tst_simulator.moc"
