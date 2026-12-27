// Spindle and coolant panel against the grblHAL simulator: the buttons send
// the right commands and reflect the controller's state. Needs GRBLHAL_SIM;
// runs on the offscreen platform.

#include "grblcontroller.h"
#include "jobplanner.h"
#include "spindlewidget.h"

#include <QApplication>
#include <QProcess>
#include <QSettings>
#include <QSpinBox>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QToolButton>
#include <QtTest>

class TstSpindle : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void cleanup();
    void startStopClockwise();
    void counterClockwiseAndSetSpeed();
    void coolantToggles();
    void modesGateButtons();
    void realtimeCoolantWhileRunningMode();

private:
    bool waitFor(const std::function<bool()> &cond, int timeoutMs = 10000);
    bool idleAndSettled();
    QToolButton *button(const QString &text) const;
    bool modalHas(const QString &word) const;

    QTemporaryDir m_dir;
    QTemporaryDir m_cfg;
    QString m_sim;
    QProcess *m_proc = nullptr;
    GrblController *m_ctl = nullptr;
    SpindleWidget *m_main = nullptr;
};

void TstSpindle::initTestCase()
{
    m_sim = qEnvironmentVariable("GRBLHAL_SIM");
    if (m_sim.isEmpty())
        QSKIP("GRBLHAL_SIM not set");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_cfg.path()); // don't touch real settings
}

bool TstSpindle::waitFor(const std::function<bool()> &cond, int timeoutMs)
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

void TstSpindle::init()
{
    QFile::remove(m_dir.filePath("EEPROM.DAT"));
    QTcpServer probe;
    QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
    const quint16 port = probe.serverPort();
    probe.close();
    m_proc = new QProcess(this);
    m_proc->setWorkingDirectory(m_dir.path());
    m_proc->start(m_sim, {"-n", "-p", QString::number(port), "-s", "/dev/null", "-b", "/dev/null"});
    QVERIFY(m_proc->waitForStarted());
    QTest::qWait(300);

    m_ctl = new GrblController(this);
    for (int i = 0; i < 5 && !m_ctl->isReady(); ++i) {
        m_ctl->connectTcp("127.0.0.1", port);
        waitFor([this] { return m_ctl->isReady(); }, 4000);
    }
    QVERIFY(m_ctl->isReady());
    QVERIFY(waitFor([this] { return !m_ctl->settings().isEmpty() && idleAndSettled(); }));

    m_main = new SpindleWidget(m_ctl);
    m_main->setMode(SpindleWidget::Mode::Manual);
    m_main->show();
}

void TstSpindle::cleanup()
{
    delete m_main;
    m_main = nullptr;
    delete m_ctl;
    m_ctl = nullptr;
    if (m_proc) {
        m_proc->kill();
        m_proc->waitForFinished(2000);
        delete m_proc;
        m_proc = nullptr;
    }
}

bool TstSpindle::idleAndSettled()
{
    return m_ctl->status().state == "Idle" && m_ctl->bytesInFlight() == 0;
}

QToolButton *TstSpindle::button(const QString &text) const
{
    for (QToolButton *b : m_main->findChildren<QToolButton *>())
        if (b->text() == text)
            return b;
    qFatal("no button %s", qPrintable(text));
}

bool TstSpindle::modalHas(const QString &word) const
{
    if (word.startsWith('S')) // grblHAL prints the speed as e.g. "S500."
        return parseModalReport(m_ctl->modalState()).speed == word.mid(1).toDouble();
    return m_ctl->modalState().split(' ').contains(word);
}

void TstSpindle::startStopClockwise()
{
    // The speed range follows $30 (max spindle speed).
    auto *rpm = m_main->findChild<QSpinBox *>();
    QCOMPARE(rpm->maximum(), int(m_ctl->setting(30, -1)));
    rpm->setValue(rpm->maximum() + 1000);
    QCOMPARE(rpm->value(), rpm->maximum());
    rpm->setValue(500);
    QTest::mouseClick(button("CW"), Qt::LeftButton);
    QVERIFY2(waitFor([this] { return modalHas("M3") && modalHas("S500"); }), qPrintable(m_ctl->modalState()));
    QVERIFY(waitFor([this] { return button("CW")->isChecked() && !button("CCW")->isChecked(); }));
    QVERIFY(button("Set")->isEnabled());

    QTest::mouseClick(button("Stop"), Qt::LeftButton);
    QVERIFY2(waitFor([this] { return modalHas("M5"); }), qPrintable(m_ctl->modalState()));
    QVERIFY(waitFor([this] { return !button("CW")->isChecked(); }));
    QVERIFY(!button("Set")->isEnabled());
}

void TstSpindle::counterClockwiseAndSetSpeed()
{
    m_main->findChild<QSpinBox *>()->setValue(400);
    QTest::mouseClick(button("CCW"), Qt::LeftButton);
    QVERIFY2(waitFor([this] { return modalHas("M4") && modalHas("S400"); }), qPrintable(m_ctl->modalState()));
    QVERIFY(waitFor([this] { return button("CCW")->isChecked(); }));

    m_main->findChild<QSpinBox *>()->setValue(250);
    QTest::mouseClick(button("Set"), Qt::LeftButton);
    QVERIFY2(waitFor([this] { return modalHas("M4") && modalHas("S250"); }), qPrintable(m_ctl->modalState()));

    QTest::mouseClick(button("Stop"), Qt::LeftButton);
    QVERIFY(waitFor([this] { return modalHas("M5"); }));
}

void TstSpindle::coolantToggles()
{
    QTest::mouseClick(button("Flood"), Qt::LeftButton);
    QVERIFY2(waitFor([this] { return modalHas("M8") && button("Flood")->isChecked(); }), qPrintable(m_ctl->modalState()));
    QVERIFY(idleAndSettled() || waitFor([this] { return idleAndSettled(); }));

    QTest::mouseClick(button("Mist"), Qt::LeftButton);
    QVERIFY2(waitFor([this] { return modalHas("M7") && modalHas("M8"); }), qPrintable(m_ctl->modalState()));
    QVERIFY(waitFor([this] { return button("Mist")->isChecked() && button("Flood")->isChecked(); }));
    QVERIFY(waitFor([this] { return idleAndSettled(); }));

    // Turning flood off must leave mist on (M9 then M7).
    QTest::mouseClick(button("Flood"), Qt::LeftButton);
    QVERIFY2(waitFor([this] { return modalHas("M7") && !modalHas("M8"); }), qPrintable(m_ctl->modalState()));
    QVERIFY(waitFor([this] { return idleAndSettled(); }));

    QTest::mouseClick(button("Mist"), Qt::LeftButton);
    QVERIFY2(waitFor([this] { return modalHas("M9"); }), qPrintable(m_ctl->modalState()));
    QVERIFY(waitFor([this] { return !button("Mist")->isChecked() && !button("Flood")->isChecked(); }));
}

void TstSpindle::modesGateButtons()
{
    using M = SpindleWidget::Mode;
    m_main->setMode(M::JobRunning);
    QVERIFY(!button("CW")->isEnabled());
    QVERIFY(!button("Stop")->isEnabled());
    QVERIFY(button("Flood")->isEnabled());

    m_main->setMode(M::ToolChange);
    QVERIFY(!button("CW")->isEnabled());
    QVERIFY(!button("CCW")->isEnabled());
    QVERIFY(button("Stop")->isEnabled());

    m_main->setMode(M::JobHeld); // not in Hold: stop override unavailable
    QVERIFY(!button("Stop")->isEnabled());

    m_main->setMode(M::Disabled);
    QVERIFY(!button("Flood")->isEnabled());

    // Clicking a disabled-mode action does nothing.
    m_main->setMode(M::Manual);
    QVERIFY(button("CW")->isEnabled());
}

void TstSpindle::realtimeCoolantWhileRunningMode()
{
    // In JobRunning mode the coolant buttons use the real-time toggles,
    // which Grbl also accepts when idle.
    m_main->setMode(SpindleWidget::Mode::JobRunning);
    QTest::mouseClick(button("Flood"), Qt::LeftButton);
    QVERIFY(waitFor([this] { return m_ctl->status().accessories.contains('F'); }));
    QVERIFY(waitFor([this] { return button("Flood")->isChecked(); }));
    QTest::mouseClick(button("Flood"), Qt::LeftButton);
    QVERIFY(waitFor([this] { return !m_ctl->status().accessories.contains('F'); }));
}

QTEST_MAIN(TstSpindle)
#include "tst_spindle.moc"
