// Keyboard jogging against the grblHAL simulator: holding a jog key moves
// the machine, releasing it (or losing focus) stops it, two keys jog
// diagonally. Needs GRBLHAL_SIM; runs on the offscreen platform.

#include "grblcontroller.h"
#include "jogwidget.h"
#include "shortcuts.h"

#include <QApplication>
#include <QLineEdit>
#include <QVBoxLayout>
#include <QProcess>
#include <QSettings>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QtTest>

class TstKeyJog : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void cleanup();
    void holdAndRelease();
    void diagonalWithTwoKeys();
    void focusLossStops();
    void incrementalStep();
    void ignoredWhileTyping();

private:
    bool waitFor(const std::function<bool()> &cond, int timeoutMs = 10000);
    void key(QEvent::Type type, Qt::Key k, bool autoRepeat = false);
    bool idleAndSettled();

    QTemporaryDir m_dir;
    QTemporaryDir m_cfg;
    QString m_sim;
    QProcess *m_proc = nullptr;
    GrblController *m_ctl = nullptr;
    QWidget *m_main = nullptr;
    JogWidget *m_jog = nullptr;
    Shortcuts *m_shortcuts = nullptr;
};

void TstKeyJog::initTestCase()
{
    m_sim = qEnvironmentVariable("GRBLHAL_SIM");
    if (m_sim.isEmpty())
        QSKIP("GRBLHAL_SIM not set");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_cfg.path()); // don't touch real settings
}

bool TstKeyJog::waitFor(const std::function<bool()> &cond, int timeoutMs)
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

void TstKeyJog::init()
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

    m_main = new QWidget;
    auto *lay = new QVBoxLayout(m_main);
    m_jog = new JogWidget(m_ctl, m_main);
    lay->addWidget(m_jog);
    lay->addWidget(new QLineEdit(m_main));
    m_shortcuts = new Shortcuts(m_main);
    new KeyJogFilter(m_shortcuts, m_jog, m_main);
    m_jog->setContinuous(true);
    m_main->show();
    m_main->activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(m_main));
    m_jog->setFocus();
}

void TstKeyJog::cleanup()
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

bool TstKeyJog::idleAndSettled()
{
    return m_ctl->status().state == "Idle" && m_ctl->bytesInFlight() == 0;
}

void TstKeyJog::key(QEvent::Type type, Qt::Key k, bool autoRepeat)
{
    QWidget *target = QApplication::focusWidget() ? QApplication::focusWidget() : m_main;
    QKeyEvent e(type, k, Qt::NoModifier, QString(), autoRepeat);
    QApplication::sendEvent(target, &e);
}

void TstKeyJog::holdAndRelease()
{
    key(QEvent::KeyPress, Qt::Key_Right);
    QVERIFY(waitFor([this] { return m_ctl->status().state == "Jog"; }, 3000));
    for (int i = 0; i < 5; ++i) { // OS auto-repeat while held
        key(QEvent::KeyPress, Qt::Key_Right, true);
        QTest::qWait(60);
    }
    QTest::qWait(400);
    QVERIFY(m_ctl->status().wpos[0] > 0.2);
    key(QEvent::KeyRelease, Qt::Key_Right);
    QVERIFY(waitFor([this] { return idleAndSettled(); }, 5000));
    const double x = m_ctl->status().wpos[0];
    QTest::qWait(500);
    QCOMPARE(m_ctl->status().wpos[0], x); // really stopped
    QVERIFY(x < 50); // not the full continuous-jog distance
}

void TstKeyJog::diagonalWithTwoKeys()
{
    key(QEvent::KeyPress, Qt::Key_Right);
    QVERIFY(waitFor([this] { return m_ctl->status().state == "Jog"; }, 3000));
    QTest::qWait(300);
    key(QEvent::KeyPress, Qt::Key_Up); // now X+ Y+: stops, then restarts diagonally
    QVERIFY(waitFor([this] { return m_ctl->status().state == "Jog" && m_ctl->status().wpos[1] > 0.2; }, 5000));
    const double x1 = m_ctl->status().wpos[0], y1 = m_ctl->status().wpos[1];
    QTest::qWait(400);
    QVERIFY(m_ctl->status().wpos[0] > x1);
    QVERIFY(m_ctl->status().wpos[1] > y1);
    key(QEvent::KeyRelease, Qt::Key_Right); // Y only now
    QTest::qWait(600);
    key(QEvent::KeyRelease, Qt::Key_Up);
    QVERIFY(waitFor([this] { return idleAndSettled(); }, 5000));
    const double x = m_ctl->status().wpos[0];
    QTest::qWait(400);
    QCOMPARE(m_ctl->status().wpos[0], x);
}

void TstKeyJog::focusLossStops()
{
    key(QEvent::KeyPress, Qt::Key_Up);
    QVERIFY(waitFor([this] { return m_ctl->status().state == "Jog"; }, 3000));
    // The key release goes to another application: we only see deactivation.
    QEvent deact(QEvent::ApplicationDeactivate);
    QApplication::sendEvent(qApp, &deact);
    QVERIFY(waitFor([this] { return idleAndSettled(); }, 5000));
    const double y = m_ctl->status().wpos[1];
    QTest::qWait(400);
    QCOMPARE(m_ctl->status().wpos[1], y);
}

void TstKeyJog::incrementalStep()
{
    m_jog->setContinuous(false);
    const double z0 = m_ctl->status().wpos[2];
    key(QEvent::KeyPress, Qt::Key_PageUp);
    key(QEvent::KeyPress, Qt::Key_PageUp, true); // auto-repeat: no extra steps
    key(QEvent::KeyRelease, Qt::Key_PageUp);
    QVERIFY(waitFor([this, z0] { return idleAndSettled() && m_ctl->status().wpos[2] > z0; }, 10000));
    QCOMPARE(m_ctl->status().wpos[2] - z0, m_jog->stepSize());
}

void TstKeyJog::ignoredWhileTyping()
{
    auto *edit = m_main->findChild<QLineEdit *>();
    edit->setFocus();
    QVERIFY(QApplication::focusWidget() == edit);
    key(QEvent::KeyPress, Qt::Key_Right);
    QTest::qWait(500);
    key(QEvent::KeyRelease, Qt::Key_Right);
    QCOMPARE(m_ctl->status().state, QStringLiteral("Idle"));
    QCOMPARE(m_ctl->status().wpos[0], 0.0);
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    TstKeyJog t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_keyjog.moc"
