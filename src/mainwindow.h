#pragma once

#include "gcodejob.h"
#include "gcodeparser.h"
#include "grblcontroller.h"

#include <QFutureWatcher>
#include <QMainWindow>

class ConsoleWidget;
class DroWidget;
class JogWidget;
class OverrideWidget;
class ToolpathView;
class QAction;
class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTimer;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);

    void openFile(const QString &path);
    // Connects with the settings currently shown in the connection bar.
    void connectToController();
    // Development aid: start the loaded job as soon as the machine is idle.
    void runWhenReady();

protected:
    void closeEvent(QCloseEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;

private:
    struct LoadedFile
    {
        QString path;
        GCodeJob job;
        Toolpath toolpath;
        QString error;
    };

    void buildUi();
    void buildConnectionBar();
    void refreshPorts();
    void toggleConnection();
    void updateActions();
    void onFileParsed();
    void runJob();
    void onJobFinished(bool completed, const QString &reason, qint64 elapsedMs);
    void onCommandError(int code, const QString &desc, const QString &command, int jobLine);
    void updateAlarmBanner();
    void updateJobStatus();
    void showAbout();

    GrblController *m_ctl;

    // Connection bar
    QComboBox *m_connType;
    QStackedWidget *m_connStack;
    QComboBox *m_portCombo;
    QComboBox *m_baudCombo;
    QLineEdit *m_hostEdit;
    QPushButton *m_connectButton;

    // Actions
    QAction *m_openAct;
    QAction *m_reloadAct;
    QAction *m_runAct;
    QAction *m_pauseAct;
    QAction *m_stopAct;
    QAction *m_homeAct;
    QAction *m_unlockAct;
    QAction *m_resetAct;

    // Widgets
    ToolpathView *m_view;
    ConsoleWidget *m_console;
    DroWidget *m_dro;
    JogWidget *m_jog;
    OverrideWidget *m_overrides;
    QFrame *m_alarmBanner;
    QLabel *m_alarmText;
    int m_lastAlarmCode = -1;

    // Status bar
    QLabel *m_connLabel;
    QLabel *m_modalLabel;
    QLabel *m_jobLabel;
    QProgressBar *m_progress;
    QTimer *m_jobTimer;

    // File
    LoadedFile m_file;
    QFutureWatcher<LoadedFile> m_loader;
};
