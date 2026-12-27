#pragma once

#include "gcodejob.h"
#include "gcodeparser.h"
#include "grblcontroller.h"
#include "jobrunner.h"

#include <QDateTime>
#include <QFutureWatcher>
#include <QMainWindow>
#include <QPointer>

struct Macro;
class ConsoleWidget;
class MacroWidget;
class ProbeDialog;
class Shortcuts;
class ToolChangeDialog;
class DroWidget;
class GCodeEditorPanel;
class JogWidget;
class OverrideWidget;
class SpindleWidget;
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
    // Development aid: open a dialog ("settings", "probe", ...) once connected.
    void openDialogWhenReady(const QString &name);

protected:
    void closeEvent(QCloseEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;

private:
    struct LoadedFile
    {
        QString path; // empty for generated jobs
        QString name;
        GCodeJob job;
        Toolpath toolpath;
        QHash<int, QString> tools; // tool descriptions from CAM comments
        QStringList source;        // the file's text, for the editor
        QString error;
    };
    static LoadedFile parseFile(const QString &path, const QString &name, const QStringList &lines);

    void buildUi();
    void buildConnectionBar();
    void refreshPorts();
    void toggleConnection();
    void updateActions();
    void onFileParsed();
    // fromEditor: the editor's text was applied; keep the editor and the camera.
    void showLoaded(LoadedFile lf, bool fromEditor = false);
    void applyEditor();
    bool applyEditorIfNeeded();
    void newProgram();
    void updateWindowTitle();
    void loadGenerated(const QString &name, const QStringList &lines);
    void runJob();
    void startFromLine();
    bool beginFileRun(int startIndex, const QStringList &preamble);
    void onFileFinished(bool completed, const QString &reason, qint64 elapsedMs);
    void onToolChange(int tool, int sourceLine);
    void runMacro(const Macro &macro);
    void openProbe();
    void openSurfacing();
    void openSettings();
    void openShortcuts();
    void gotoWorkZeroSafe();
    void buildToolChangeMenu(QMenu *menu);
    void applyRunnerOptions();
    void onCommandError(int code, const QString &desc, const QString &command, int jobLine);
    void updateAlarmBanner();
    void updateJobStatus();
    void showAbout();

    GrblController *m_ctl;
    JobRunner *m_runner;
    Shortcuts *m_shortcuts;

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
    QAction *m_startFromAct;
    QAction *m_probeAct;
    QAction *m_surfaceAct;
    QAction *m_settingsAct;
    QAction *m_toolPromptAct;
    QList<QAction *> m_machineActions; // need a connected, idle machine

    // Widgets
    ToolpathView *m_view;
    ConsoleWidget *m_console;
    DroWidget *m_dro;
    JogWidget *m_jog;
    OverrideWidget *m_overrides;
    SpindleWidget *m_spindle;
    MacroWidget *m_macros;
    GCodeEditorPanel *m_editor;
    QPointer<ToolChangeDialog> m_toolDialog;
    QPointer<ProbeDialog> m_probeDialog;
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
    QDateTime m_jobStartedAt;
    QString m_jobName;
    int m_lastSourceLine = -1; // last line reported by the running job
    int m_resumeHint = -1;     // where the last unfinished job got to
    bool m_warnedInches = false;
    QFutureWatcher<LoadedFile> m_loader;
};
