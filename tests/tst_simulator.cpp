// Integration tests that drive the real grblHAL firmware via grblHAL_sim.
//
//   GRBLHAL_SIM=/path/to/grblHAL_sim ctest --output-on-failure
//
// Skipped when GRBLHAL_SIM is not set.

#include "grblcontroller.h"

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

private:
    bool waitFor(const std::function<bool()> &cond, int timeoutMs = 10000);
    void connectSim();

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

QTEST_GUILESS_MAIN(TstSimulator)
#include "tst_simulator.moc"
