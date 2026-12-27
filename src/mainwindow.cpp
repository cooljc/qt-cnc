#include "mainwindow.h"

#include "consolewidget.h"
#include "drowidget.h"
#include "gcodeeditor.h"
#include "grblstrings.h"
#include "jobplanner.h"
#include "jogwidget.h"
#include "macros.h"
#include "overridewidget.h"
#include "spindlewidget.h"
#include "probedialog.h"
#include "settingsdialog.h"
#include "shortcuts.h"
#include "surfacing.h"
#include "toolpathview.h"
#include "wizarddialogs.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QProgressBar>
#include <QPushButton>
#include <QSerialPortInfo>
#include <QSettings>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QTime>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent>

namespace {

QString formatDuration(qint64 ms)
{
    return QTime::fromMSecsSinceStartOfDay(int(ms % (24 * 3600 * 1000))).toString(QStringLiteral("HH:mm:ss"));
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_ctl(new GrblController(this))
    , m_runner(new JobRunner(m_ctl, this))
    , m_shortcuts(new Shortcuts(this))
{
    setWindowTitle(tr("qt-cnc"));
    setAcceptDrops(true);
    buildUi();

    connect(m_ctl, &GrblController::message, m_console, &ConsoleWidget::appendMessage);
    connect(m_ctl, &GrblController::connectionChanged, this, [this] { updateActions(); });
    connect(m_ctl, &GrblController::firmwareDetected, this, [this] { updateActions(); });
    connect(m_ctl, &GrblController::jobStateChanged, this, [this] {
        updateActions();
        updateJobStatus();
    });
    connect(m_ctl, &GrblController::statusChanged, this, [this](const MachineStatus &s) {
        m_view->setToolPosition(QVector3D(float(s.wpos[0]), float(s.wpos[1]), float(s.wpos[2])));
        updateAlarmBanner();
        updateActions();
    });
    connect(m_ctl, &GrblController::modalStateChanged, this, [this](const QString &m) {
        m_modalLabel->setText(m);
    });
    connect(m_runner, &JobRunner::fileProgress, this, [this](int done, int total, int srcLine) {
        m_progress->setMaximum(std::max(1, total));
        m_progress->setValue(done);
        m_view->setAckedLine(srcLine);
        m_editor->setRunningLine(srcLine);
        if (srcLine >= 0)
            m_lastSourceLine = srcLine;
    });
    connect(m_runner, &JobRunner::fileFinished, this, &MainWindow::onFileFinished);
    connect(m_runner, &JobRunner::toolChangeRequired, this, &MainWindow::onToolChange);
    connect(m_runner, &JobRunner::toolChangeReady, this, [this] { updateActions(); });
    connect(m_runner, &JobRunner::sectionStarted, this, [this] {
        updateActions();
        updateJobStatus();
    });
    connect(m_runner, &JobRunner::programFinished, this, [this](const QString &name, bool ok, const QString &reason) {
        m_console->appendMessage(ok ? GrblController::MessageKind::Success : GrblController::MessageKind::Warning,
                                 ok ? tr("%1 finished").arg(name) : tr("%1 stopped: %2").arg(name, reason));
        updateActions();
        updateJobStatus();
    });
    connect(m_ctl, &GrblController::settingsChanged, this, [this] {
        if (!m_warnedInches && m_ctl->setting(13, 0) != 0) {
            m_warnedInches = true;
            m_console->appendMessage(GrblController::MessageKind::Warning,
                                     tr("$13=1: the controller reports positions in inches, but qt-cnc shows and jogs in "
                                        "millimetres. Set $13=0 in the controller settings."));
        }
    });
    connect(m_ctl, &GrblController::connectionChanged, this, [this](GrblController::Connection c) {
        if (c == GrblController::Connection::Disconnected)
            m_warnedInches = false;
    });
    connect(m_ctl, &GrblController::commandError, this, &MainWindow::onCommandError);
    connect(m_ctl, &GrblController::alarm, this, [this](int code) {
        m_lastAlarmCode = code;
        updateAlarmBanner();
    });
    connect(&m_loader, &QFutureWatcher<LoadedFile>::finished, this, &MainWindow::onFileParsed);

    QSettings settings;
    restoreGeometry(settings.value(QStringLiteral("window/geometry")).toByteArray());
    restoreState(settings.value(QStringLiteral("window/state")).toByteArray());

    applyRunnerOptions();
    updateActions();
    updateAlarmBanner();
}

// ---------------------------------------------------------------------------
// UI construction
// ---------------------------------------------------------------------------

void MainWindow::buildUi()
{
    QStyle *st = style();

    // Actions
    m_openAct = new QAction(st->standardIcon(QStyle::SP_DialogOpenButton), tr("&Open G-code..."), this);
    m_openAct->setShortcut(QKeySequence::Open);
    connect(m_openAct, &QAction::triggered, this, [this] {
        QSettings s;
        const QString dir = s.value(QStringLiteral("file/lastDir")).toString();
        const QString path = QFileDialog::getOpenFileName(this, tr("Open G-code"), dir,
            tr("G-code (*.gcode *.nc *.ngc *.tap *.gc *.g *.cnc *.txt);;All files (*)"));
        if (!path.isEmpty())
            openFile(path);
    });

    m_startFromAct = new QAction(tr("Start From &Line..."), this);
    m_startFromAct->setToolTip(tr("Run the loaded file from a chosen line, e.g. to recover a job that was stopped"));
    connect(m_startFromAct, &QAction::triggered, this, &MainWindow::startFromLine);

    m_reloadAct = new QAction(st->standardIcon(QStyle::SP_BrowserReload), tr("&Reload file"), this);
    m_reloadAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_R));
    connect(m_reloadAct, &QAction::triggered, this, [this] {
        if (!m_file.path.isEmpty())
            openFile(m_file.path);
    });

    m_runAct = new QAction(st->standardIcon(QStyle::SP_MediaPlay), tr("Run job"), this);
    connect(m_runAct, &QAction::triggered, this, &MainWindow::runJob);

    m_pauseAct = new QAction(st->standardIcon(QStyle::SP_MediaPause), tr("Pause"), this);
    connect(m_pauseAct, &QAction::triggered, this, [this] {
        if (m_ctl->jobState() == GrblController::JobState::Running)
            m_ctl->pauseJob();
        else if (m_ctl->jobState() == GrblController::JobState::Paused)
            m_ctl->resumeJob();
        else
            m_ctl->feedHold();
    });

    m_stopAct = new QAction(st->standardIcon(QStyle::SP_MediaStop), tr("Stop"), this);
    m_stopAct->setToolTip(tr("Stop the job: feed hold, then reset once the machine has stopped"));
    connect(m_stopAct, &QAction::triggered, this, [this] {
        if (m_ctl->jobState() != GrblController::JobState::Idle)
            m_ctl->stopJob();
        else if (m_runner->inToolChange())
            m_runner->abortToolChange();
        else
            m_ctl->jogCancel();
    });

    m_homeAct = new QAction(st->standardIcon(QStyle::SP_DirHomeIcon), tr("Home"), this);
    m_homeAct->setToolTip(tr("Run the homing cycle ($H)"));
    connect(m_homeAct, &QAction::triggered, m_ctl, &GrblController::home);

    m_unlockAct = new QAction(st->standardIcon(QStyle::SP_DialogApplyButton), tr("Unlock"), this);
    m_unlockAct->setToolTip(tr("Clear the alarm lock ($X)"));
    connect(m_unlockAct, &QAction::triggered, m_ctl, &GrblController::unlock);

    m_resetAct = new QAction(st->standardIcon(QStyle::SP_BrowserStop), tr("Reset"), this);
    m_resetAct->setToolTip(tr("Soft reset the controller (Ctrl-X)"));
    connect(m_resetAct, &QAction::triggered, m_ctl, &GrblController::softReset);

    m_probeAct = new QAction(tr("&Probe..."), this);
    connect(m_probeAct, &QAction::triggered, this, &MainWindow::openProbe);
    m_surfaceAct = new QAction(tr("&Surfacing..."), this);
    connect(m_surfaceAct, &QAction::triggered, this, &MainWindow::openSurfacing);
    m_toolPromptAct = new QAction(tr("Show Tool Change Prompt"), this);
    connect(m_toolPromptAct, &QAction::triggered, this, [this] {
        if (m_runner->inToolChange())
            onToolChange(m_runner->pendingTool(), m_runner->pendingToolSourceLine());
    });
    m_settingsAct = new QAction(tr("Controller &Settings..."), this);
    connect(m_settingsAct, &QAction::triggered, this, &MainWindow::openSettings);

    auto *zeroAll = new QAction(tr("Set Work &Zero (all axes)"), this);
    connect(zeroAll, &QAction::triggered, this, [this] {
        m_ctl->setWorkZero(m_ctl->status().axisCount >= 4 ? QStringLiteral("XYZA") : QStringLiteral("XYZ"));
    });
    auto *gotoZero = new QAction(tr("&Go to Work Zero"), this);
    gotoZero->setToolTip(tr("Rise to Z5 if lower, move to X0 Y0, then down to Z0"));
    connect(gotoZero, &QAction::triggered, this, &MainWindow::gotoWorkZeroSafe);
    m_machineActions = {zeroAll, gotoZero};

    // Shortcut-only actions (see Tools > Keyboard Shortcuts).
    auto hidden = [this](const QString &id, auto fn) {
        auto *a = new QAction(this);
        connect(a, &QAction::triggered, this, fn);
        addAction(a);
        m_shortcuts->bindAction(id, a);
        return a;
    };
    hidden(QStringLiteral("jog.stepUp"), [this] { m_jog->changeStep(1); });
    hidden(QStringLiteral("jog.stepDown"), [this] { m_jog->changeStep(-1); });
    hidden(QStringLiteral("jog.rateUp"), [this] { m_jog->changeRate(10); });
    hidden(QStringLiteral("jog.rateDown"), [this] { m_jog->changeRate(-10); });
    hidden(QStringLiteral("jog.incremental"), [this] { m_jog->setContinuous(false); });
    hidden(QStringLiteral("jog.continuous"), [this] { m_jog->setContinuous(true); });
    hidden(QStringLiteral("ov.feedUp"), [this] { m_ctl->setFeedOverride(m_ctl->status().feedOverride + 10); });
    hidden(QStringLiteral("ov.feedDown"), [this] { m_ctl->setFeedOverride(m_ctl->status().feedOverride - 10); });
    hidden(QStringLiteral("ov.spindleUp"), [this] { m_ctl->setSpindleOverride(m_ctl->status().spindleOverride + 10); });
    hidden(QStringLiteral("ov.spindleDown"), [this] { m_ctl->setSpindleOverride(m_ctl->status().spindleOverride - 10); });
    hidden(QStringLiteral("view.console"), [this] { m_console->focusInput(); });
    m_shortcuts->bindAction(QStringLiteral("job.run"), m_runAct);
    m_shortcuts->bindAction(QStringLiteral("job.pause"), m_pauseAct);
    m_shortcuts->bindAction(QStringLiteral("job.stop"), m_stopAct);
    m_shortcuts->bindAction(QStringLiteral("machine.home"), m_homeAct);
    m_shortcuts->bindAction(QStringLiteral("machine.unlock"), m_unlockAct);
    m_shortcuts->bindAction(QStringLiteral("machine.zeroAll"), zeroAll);
    m_shortcuts->bindAction(QStringLiteral("machine.gotoZero"), gotoZero);

    // Menus
    m_editor = new GCodeEditorPanel(this);
    QMenu *file = menuBar()->addMenu(tr("&File"));
    file->addAction(m_editor->newAction());
    file->addAction(m_openAct);
    file->addAction(m_reloadAct);
    file->addAction(m_editor->saveAction());
    file->addAction(m_editor->saveAsAction());
    file->addSeparator();
    file->addAction(m_startFromAct);
    file->addSeparator();
    QAction *quit = file->addAction(tr("&Quit"), this, &QWidget::close);
    quit->setShortcut(QKeySequence::Quit);

    QMenu *machine = menuBar()->addMenu(tr("&Machine"));
    machine->addAction(m_runAct);
    machine->addAction(m_pauseAct);
    machine->addAction(m_stopAct);
    machine->addSeparator();
    machine->addAction(m_homeAct);
    machine->addAction(m_unlockAct);
    machine->addAction(m_resetAct);
    machine->addSeparator();
    machine->addAction(m_machineActions.at(0));
    machine->addAction(m_machineActions.at(1));
    machine->addSeparator();
    machine->addAction(m_toolPromptAct);
    buildToolChangeMenu(machine->addMenu(tr("&Tool Changes (M6)")));

    QMenu *tools = menuBar()->addMenu(tr("&Tools"));
    tools->addAction(m_probeAct);
    tools->addAction(m_surfaceAct);
    tools->addSeparator();
    tools->addAction(m_settingsAct);
    tools->addAction(tr("&Keyboard Shortcuts..."), this, &MainWindow::openShortcuts);
    tools->addAction(tr("Job &History..."), this, [this] { JobHistoryDialog(this).exec(); });

    QMenu *viewMenu = menuBar()->addMenu(tr("&View"));

    QMenu *help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("&About"), this, &MainWindow::showAbout);

    // Toolbars
    buildConnectionBar();

    QToolBar *jobBar = addToolBar(tr("Job"));
    jobBar->setObjectName(QStringLiteral("jobToolbar"));
    jobBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    jobBar->addAction(m_openAct);
    jobBar->addAction(m_runAct);
    jobBar->addAction(m_pauseAct);
    jobBar->addAction(m_stopAct);

    QToolBar *machineBar = addToolBar(tr("Machine"));
    machineBar->setObjectName(QStringLiteral("machineToolbar"));
    machineBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    machineBar->addAction(m_homeAct);
    machineBar->addAction(m_unlockAct);
    machineBar->addAction(m_resetAct);

    // Central: alarm banner + view preset buttons + 3D view
    auto *central = new QWidget(this);
    auto *cl = new QVBoxLayout(central);
    cl->setContentsMargins(0, 0, 0, 0);
    cl->setSpacing(0);

    m_alarmBanner = new QFrame(central);
    m_alarmBanner->setStyleSheet(QStringLiteral("QFrame { background:#dc2626; } QLabel { color:white; font-weight:bold; }"));
    auto *al = new QHBoxLayout(m_alarmBanner);
    al->setContentsMargins(10, 6, 10, 6);
    m_alarmText = new QLabel(m_alarmBanner);
    m_alarmText->setWordWrap(true);
    al->addWidget(m_alarmText, 1);
    for (QAction *a : {m_unlockAct, m_homeAct, m_resetAct}) {
        auto *b = new QToolButton(m_alarmBanner);
        b->setDefaultAction(a);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        al->addWidget(b);
    }
    cl->addWidget(m_alarmBanner);

    m_view = new ToolpathView(central);

    auto *viewBar = new QHBoxLayout;
    viewBar->setContentsMargins(6, 4, 6, 4);
    viewBar->addWidget(new QLabel(tr("View:"), central));
    const std::pair<QString, ToolpathView::Preset> presets[] = {
        {tr("Top"), ToolpathView::Preset::Top},
        {tr("Front"), ToolpathView::Preset::Front},
        {tr("3D"), ToolpathView::Preset::Iso},
    };
    for (const auto &[name, preset] : presets) {
        auto *b = new QToolButton(central);
        b->setText(name);
        const auto p = preset;
        connect(b, &QToolButton::clicked, m_view, [this, p] { m_view->viewPreset(p); });
        viewBar->addWidget(b);
    }
    auto *fit = new QToolButton(central);
    fit->setText(tr("Fit"));
    fit->setToolTip(tr("Fit the toolpath in the view (or double-click the view)"));
    connect(fit, &QToolButton::clicked, m_view, &ToolpathView::fitToView);
    viewBar->addWidget(fit);
    viewBar->addStretch();
    auto *hint = new QLabel(tr("Left-drag: rotate   Right-drag: pan   Wheel: zoom"), central);
    {
        QPalette pal = hint->palette();
        pal.setColor(QPalette::WindowText, pal.color(QPalette::PlaceholderText));
        hint->setPalette(pal);
    }
    viewBar->addWidget(hint);
    cl->addLayout(viewBar);
    cl->addWidget(m_view, 1);
    setCentralWidget(central);

    // Docks
    auto addDock = [&](QWidget *w, const QString &title, const QString &name, Qt::DockWidgetArea area) {
        auto *d = new QDockWidget(title, this);
        d->setObjectName(name);
        d->setWidget(w);
        d->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable | QDockWidget::DockWidgetClosable);
        addDockWidget(area, d);
        viewMenu->addAction(d->toggleViewAction());
        return d;
    };
    m_dro = new DroWidget(m_ctl, this);
    m_jog = new JogWidget(m_ctl, this);
    m_overrides = new OverrideWidget(m_ctl, this);
    m_spindle = new SpindleWidget(m_ctl, this);
    m_console = new ConsoleWidget(this);
    connect(m_console, &ConsoleWidget::commandEntered, m_ctl, &GrblController::sendCommand);
    m_macros = new MacroWidget(m_shortcuts, this, this);
    connect(m_macros, &MacroWidget::runRequested, this, &MainWindow::runMacro);
    new KeyJogFilter(m_shortcuts, m_jog, this);

    QDockWidget *droDock = addDock(m_dro, tr("Position"), QStringLiteral("droDock"), Qt::RightDockWidgetArea);
    QDockWidget *jogDock = addDock(m_jog, tr("Jog"), QStringLiteral("jogDock"), Qt::RightDockWidgetArea);
    QDockWidget *ovDock = addDock(m_overrides, tr("Overrides"), QStringLiteral("overrideDock"), Qt::RightDockWidgetArea);
    QDockWidget *spindleDock = addDock(m_spindle, tr("Spindle && Coolant"), QStringLiteral("spindleDock"), Qt::RightDockWidgetArea);
    QDockWidget *editorDock = addDock(m_editor, tr("G-code Editor"), QStringLiteral("editorDock"), Qt::LeftDockWidgetArea);
    QDockWidget *conDock = addDock(m_console, tr("Console"), QStringLiteral("consoleDock"), Qt::BottomDockWidgetArea);
    QDockWidget *macroDock = addDock(m_macros, tr("Macros"), QStringLiteral("macroDock"), Qt::BottomDockWidgetArea);
    splitDockWidget(droDock, jogDock, Qt::Vertical);
    splitDockWidget(jogDock, ovDock, Qt::Vertical);
    splitDockWidget(ovDock, spindleDock, Qt::Vertical);
    splitDockWidget(conDock, macroDock, Qt::Horizontal);
    resizeDocks({droDock}, {380}, Qt::Horizontal);
    resizeDocks({conDock}, {200}, Qt::Vertical);
    resizeDocks({editorDock}, {420}, Qt::Horizontal);
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);

    connect(m_editor, &GCodeEditorPanel::applyRequested, this, &MainWindow::applyEditor);
    connect(m_editor, &GCodeEditorPanel::newRequested, this, &MainWindow::newProgram);
    connect(m_editor, &GCodeEditorPanel::modificationChanged, this, &MainWindow::updateWindowTitle);
    connect(m_editor, &GCodeEditorPanel::saved, this, [this](const QString &path) {
        m_file.path = path;
        m_file.name = QFileInfo(path).fileName();
        m_file.job.fileName = m_file.name;
        updateWindowTitle();
        updateActions();
        statusBar()->showMessage(tr("Saved %1").arg(path), 4000);
    });
    connect(m_editor, &GCodeEditorPanel::selectedLinesChanged, this, [this](int first, int last) {
        if (!m_runner->fileRunActive())
            m_view->setHighlightedLines(first, last);
    });
    connect(m_editor, &GCodeEditorPanel::runFromLineRequested, this, [this](int line) {
        if (!applyEditorIfNeeded() || !m_startFromAct->isEnabled()) {
            statusBar()->showMessage(tr("Connect, and wait for the machine to be idle, to run the program."), 5000);
            return;
        }
        m_resumeHint = line;
        startFromLine();
    });
    setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);

    // Status bar
    m_connLabel = new QLabel(tr("Disconnected"), this);
    m_modalLabel = new QLabel(this);
    m_modalLabel->setToolTip(tr("Parser state ($G)"));
    m_jobLabel = new QLabel(this);
    m_progress = new QProgressBar(this);
    m_progress->setMaximumWidth(220);
    m_progress->setTextVisible(true);
    m_progress->setValue(0);
    statusBar()->addWidget(m_connLabel);
    statusBar()->addWidget(m_modalLabel, 1);
    statusBar()->addPermanentWidget(m_jobLabel);
    statusBar()->addPermanentWidget(m_progress);

    m_jobTimer = new QTimer(this);
    m_jobTimer->setInterval(500);
    connect(m_jobTimer, &QTimer::timeout, this, &MainWindow::updateJobStatus);

    resize(1400, 900);
}

void MainWindow::buildConnectionBar()
{
    QSettings s;
    QToolBar *bar = addToolBar(tr("Connection"));
    bar->setObjectName(QStringLiteral("connectionToolbar"));

    m_connType = new QComboBox(bar);
    m_connType->addItem(tr("USB / Serial"));
    m_connType->addItem(tr("Network (Telnet)"));
    m_connType->setToolTip(tr("Connection type"));

    m_connStack = new QStackedWidget(bar);

    auto *serial = new QWidget(m_connStack);
    auto *sl = new QHBoxLayout(serial);
    sl->setContentsMargins(0, 0, 0, 0);
    m_portCombo = new QComboBox(serial);
    m_portCombo->setEditable(true);
    m_portCombo->setMinimumWidth(220);
    m_portCombo->setToolTip(tr("Serial port"));
    auto *refresh = new QToolButton(serial);
    refresh->setIcon(style()->standardIcon(QStyle::SP_BrowserReload));
    refresh->setToolTip(tr("Refresh port list"));
    connect(refresh, &QToolButton::clicked, this, &MainWindow::refreshPorts);
    m_baudCombo = new QComboBox(serial);
    for (int b : {9600, 19200, 38400, 57600, 115200, 230400, 250000, 500000, 921600})
        m_baudCombo->addItem(QString::number(b), b);
    m_baudCombo->setCurrentText(s.value(QStringLiteral("conn/baud"), QStringLiteral("115200")).toString());
    m_baudCombo->setToolTip(tr("Baud rate"));
    sl->addWidget(m_portCombo);
    sl->addWidget(refresh);
    sl->addWidget(m_baudCombo);

    auto *net = new QWidget(m_connStack);
    auto *nl = new QHBoxLayout(net);
    nl->setContentsMargins(0, 0, 0, 0);
    m_hostEdit = new QLineEdit(net);
    m_hostEdit->setPlaceholderText(tr("host:port (e.g. 192.168.1.50:23)"));
    m_hostEdit->setText(s.value(QStringLiteral("conn/host"), QStringLiteral("192.168.1.50:23")).toString());
    m_hostEdit->setMinimumWidth(220);
    nl->addWidget(m_hostEdit);

    m_connStack->addWidget(serial);
    m_connStack->addWidget(net);
    connect(m_connType, &QComboBox::currentIndexChanged, m_connStack, &QStackedWidget::setCurrentIndex);
    m_connType->setCurrentIndex(s.value(QStringLiteral("conn/type"), 0).toInt());
    m_connStack->setCurrentIndex(m_connType->currentIndex());

    m_connectButton = new QPushButton(tr("Connect"), bar);
    m_connectButton->setMinimumWidth(100);
    connect(m_connectButton, &QPushButton::clicked, this, &MainWindow::toggleConnection);
    connect(m_hostEdit, &QLineEdit::returnPressed, this, &MainWindow::toggleConnection);

    bar->addWidget(m_connType);
    bar->addWidget(m_connStack);
    bar->addWidget(m_connectButton);

    refreshPorts();
}

void MainWindow::refreshPorts()
{
    const QString current = m_portCombo->currentData().toString().isEmpty()
        ? QSettings().value(QStringLiteral("conn/port")).toString()
        : m_portCombo->currentData().toString();
    m_portCombo->clear();
    const auto ports = QSerialPortInfo::availablePorts();
    for (const QSerialPortInfo &p : ports) {
        QString label = p.portName();
        const QString desc = !p.description().isEmpty() ? p.description() : p.manufacturer();
        if (!desc.isEmpty())
            label += QStringLiteral("  -  ") + desc;
        m_portCombo->addItem(label, p.systemLocation());
    }
    const int idx = m_portCombo->findData(current);
    if (idx >= 0)
        m_portCombo->setCurrentIndex(idx);
    else if (!current.isEmpty() && ports.isEmpty())
        m_portCombo->setEditText(current);
}

// ---------------------------------------------------------------------------
// Connection
// ---------------------------------------------------------------------------

void MainWindow::connectToController()
{
    if (m_ctl->connection() == GrblController::Connection::Disconnected)
        toggleConnection();
}

void MainWindow::runWhenReady()
{
    auto *poll = new QTimer(this);
    connect(poll, &QTimer::timeout, this, [this, poll] {
        if (m_runAct->isEnabled() && m_ctl->bytesInFlight() == 0) {
            poll->deleteLater();
            runJob();
        }
    });
    poll->start(200);
}

void MainWindow::openDialogWhenReady(const QString &name)
{
    auto *poll = new QTimer(this);
    connect(poll, &QTimer::timeout, this, [this, poll, name] {
        if (!m_ctl->isReady() || m_ctl->settings().isEmpty() || m_ctl->status().state != QLatin1String("Idle")
            || m_ctl->bytesInFlight() != 0)
            return;
        poll->deleteLater();
        if (name == QLatin1String("settings"))
            QTimer::singleShot(0, this, &MainWindow::openSettings);
        else if (name == QLatin1String("probe"))
            openProbe();
        else if (name == QLatin1String("shortcuts"))
            QTimer::singleShot(0, this, &MainWindow::openShortcuts);
        else if (name == QLatin1String("surfacing"))
            QTimer::singleShot(0, this, &MainWindow::openSurfacing);
        else if (name == QLatin1String("startfrom"))
            QTimer::singleShot(0, this, &MainWindow::startFromLine);
        else if (name == QLatin1String("run"))
            runJob();
    });
    poll->start(200);
}

void MainWindow::toggleConnection()
{
    if (m_ctl->connection() != GrblController::Connection::Disconnected) {
        if (m_ctl->jobState() != GrblController::JobState::Idle || m_runner->fileRunActive()) {
            if (QMessageBox::warning(this, tr("Disconnect"), tr("A job is running. Disconnecting will abandon it. Disconnect anyway?"),
                                     QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
                return;
        }
        m_ctl->disconnectFromController();
        return;
    }

    QSettings s;
    s.setValue(QStringLiteral("conn/type"), m_connType->currentIndex());
    if (m_connType->currentIndex() == 0) {
        QString port = m_portCombo->currentData().toString();
        if (port.isEmpty() || m_portCombo->currentText() != m_portCombo->itemText(m_portCombo->currentIndex()))
            port = m_portCombo->currentText().section(QLatin1Char(' '), 0, 0);
        if (port.isEmpty()) {
            QMessageBox::information(this, tr("Connect"), tr("No serial port selected. Plug in the controller and press refresh."));
            return;
        }
        const int baud = m_baudCombo->currentText().toInt();
        s.setValue(QStringLiteral("conn/port"), port);
        s.setValue(QStringLiteral("conn/baud"), baud);
        m_ctl->connectSerial(port, baud);
    } else {
        const QString text = m_hostEdit->text().trimmed();
        QString host = text;
        quint16 port = 23;
        const int colon = text.lastIndexOf(QLatin1Char(':'));
        if (colon > 0) {
            host = text.left(colon);
            port = quint16(text.mid(colon + 1).toUInt());
        }
        if (host.isEmpty() || port == 0) {
            QMessageBox::information(this, tr("Connect"), tr("Enter the controller's address as host:port."));
            return;
        }
        s.setValue(QStringLiteral("conn/host"), text);
        m_ctl->connectTcp(host, port);
    }
}

void MainWindow::updateActions()
{
    using C = GrblController::Connection;
    using J = GrblController::JobState;
    const C conn = m_ctl->connection();
    const bool ready = conn == C::Connected;
    const J js = m_ctl->jobState();
    const bool idleJob = js == J::Idle;
    const bool machineIdle = m_ctl->status().state == QLatin1String("Idle");
    const bool fileRun = m_runner->fileRunActive();
    const bool toolChange = m_runner->inToolChange();
    const bool program = m_runner->programActive();
    // Manual control: nothing running, or a job waiting at a tool change.
    const bool manual = ready && idleJob && (!fileRun || toolChange);

    m_connectButton->setText(conn == C::Disconnected ? tr("Connect") : tr("Disconnect"));
    m_connType->setEnabled(conn == C::Disconnected);
    m_connStack->setEnabled(conn == C::Disconnected);

    const bool canStart = ready && idleJob && !fileRun && !program && machineIdle && !m_file.job.isEmpty() && !m_loader.isRunning();
    m_openAct->setEnabled(idleJob && !fileRun);
    m_reloadAct->setEnabled(idleJob && !fileRun && !m_file.path.isEmpty());
    m_editor->setEditable(!fileRun && !m_loader.isRunning());
    m_runAct->setEnabled(canStart);
    m_startFromAct->setEnabled(canStart);
    m_pauseAct->setEnabled(ready && !toolChange);
    m_pauseAct->setText(js == J::Paused ? tr("Resume") : tr("Pause"));
    m_pauseAct->setIcon(style()->standardIcon(js == J::Paused ? QStyle::SP_MediaPlay : QStyle::SP_MediaPause));
    m_stopAct->setEnabled(ready && (js == J::Running || js == J::Paused || toolChange));
    m_homeAct->setEnabled(manual);
    m_unlockAct->setEnabled(manual);
    m_resetAct->setEnabled(ready);
    m_console->setInputEnabled(manual);
    m_probeAct->setEnabled(ready);
    m_surfaceAct->setEnabled(idleJob && !fileRun);
    m_settingsAct->setEnabled(ready && idleJob && !fileRun && !program);
    m_toolPromptAct->setEnabled(toolChange);
    for (QAction *a : std::as_const(m_machineActions))
        a->setEnabled(manual && !program);
    const bool idleControl = manual && !program && machineIdle && (!toolChange || m_runner->canContinueToolChange());
    m_macros->setRunEnabled(idleControl);
    using SM = SpindleWidget::Mode;
    m_spindle->setMode(!ready                         ? SM::Disabled
                       : toolChange                   ? (machineIdle && !program ? SM::ToolChange : SM::Disabled)
                       : idleControl                  ? SM::Manual
                       : js == J::Paused              ? SM::JobHeld
                       : js == J::Running && !program ? SM::JobRunning
                                                      : SM::Disabled);

    QString connText;
    switch (conn) {
    case C::Disconnected: connText = tr("Disconnected"); break;
    case C::Connecting: connText = tr("Connecting to %1...").arg(m_ctl->connectionDescription()); break;
    case C::Connected: {
        const FirmwareInfo &fw = m_ctl->firmware();
        connText = tr("%1 %2 on %3").arg(fw.platform, fw.version, m_ctl->connectionDescription());
        break;
    }
    }
    m_connLabel->setText(connText);
    if (conn != C::Connected)
        m_modalLabel->clear();
}

void MainWindow::updateAlarmBanner()
{
    const bool alarm = m_ctl->isReady() && m_ctl->isAlarm();
    if (!alarm) {
        m_lastAlarmCode = -1;
        m_alarmBanner->setVisible(false);
        return;
    }
    if (m_lastAlarmCode >= 0)
        m_alarmText->setText(tr("ALARM %1: %2").arg(m_lastAlarmCode).arg(GrblStrings::alarm(m_lastAlarmCode)));
    else
        m_alarmText->setText(tr("ALARM - the machine is locked. Home the machine, or unlock it if you are sure the position is correct."));
    m_alarmBanner->setVisible(true);
}

// ---------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------

MainWindow::LoadedFile MainWindow::parseFile(const QString &path, const QString &name, const QStringList &lines)
{
    LoadedFile lf;
    lf.path = path;
    lf.name = name;
    lf.job = prepareJob(lines, name);
    lf.toolpath = parseToolpath(lines);
    lf.tools = toolDescriptions(lines);
    lf.source = lines;
    return lf;
}

void MainWindow::openFile(const QString &path)
{
    if (m_ctl->jobState() != GrblController::JobState::Idle || m_runner->fileRunActive())
        return;
    if (!m_editor->maybeSave(path == m_file.path ? tr("Save them before reloading the file? Discard reloads it as it was.")
                                                 : tr("Save the changes before opening %1?").arg(QFileInfo(path).fileName())))
        return;
    QSettings().setValue(QStringLiteral("file/lastDir"), QFileInfo(path).absolutePath());
    m_view->setPlaceholderText(tr("Loading %1...").arg(QFileInfo(path).fileName()));
    m_view->clearToolpath();
    m_file = LoadedFile{};
    updateActions();
    statusBar()->showMessage(tr("Loading %1...").arg(path));

    m_loader.setFuture(QtConcurrent::run([path]() {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            LoadedFile lf;
            lf.path = path;
            lf.error = f.errorString();
            return lf;
        }
        QStringList lines = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'));
        for (QString &l : lines) {
            if (l.endsWith(QLatin1Char('\r')))
                l.chop(1);
        }
        return parseFile(path, QFileInfo(path).fileName(), lines);
    }));
    updateActions();
}

void MainWindow::loadGenerated(const QString &name, const QStringList &lines)
{
    if (m_ctl->jobState() != GrblController::JobState::Idle || m_runner->fileRunActive() || m_loader.isRunning())
        return;
    if (!m_editor->maybeSave(tr("Save the changes before replacing the program?")))
        return;
    showLoaded(parseFile(QString(), name, lines));
}

void MainWindow::onFileParsed()
{
    showLoaded(m_loader.result());
}

void MainWindow::showLoaded(LoadedFile lf, bool fromEditor)
{
    if (fromEditor) {
        m_file = std::move(lf);
        m_resumeHint = -1;
        m_view->setToolpath(m_file.toolpath, m_file.name, false);
        const auto [first, last] = m_editor->selectedLines();
        m_view->setHighlightedLines(first, last);
        m_progress->setMaximum(std::max(1, int(m_file.job.lines.size())));
        m_progress->setValue(0);
        m_jobLabel->setText(tr("%n line(s)", nullptr, int(m_file.job.lines.size())));
        m_editor->markApplied();
        m_editor->setPreviewWarnings(m_file.toolpath.warnings);
        updateActions();
        return;
    }
    statusBar()->clearMessage();
    m_view->setPlaceholderText(tr("Open a G-code file (Ctrl+O) or drop one here"));
    if (!lf.error.isEmpty()) {
        QMessageBox::warning(this, tr("Open G-code"), tr("Could not open %1:\n%2").arg(lf.path, lf.error));
        updateActions();
        return;
    }
    m_file = std::move(lf);
    m_resumeHint = -1;
    const QString name = m_file.name;
    m_view->setToolpath(m_file.toolpath, name);
    m_editor->setContent(name, m_file.path, m_file.source);
    m_editor->setPreviewWarnings(m_file.toolpath.warnings);
    updateWindowTitle();
    m_progress->setMaximum(std::max(1, int(m_file.job.lines.size())));
    m_progress->setValue(0);
    m_jobLabel->setText(tr("%n line(s)", nullptr, int(m_file.job.lines.size())));
    m_console->appendMessage(GrblController::MessageKind::Info,
                             tr("Loaded %1: %2 lines to send, %3 mm cutting, %4 mm rapid")
                                 .arg(name)
                                 .arg(m_file.job.lines.size())
                                 .arg(m_file.toolpath.feedLength, 0, 'f', 0)
                                 .arg(m_file.toolpath.rapidLength, 0, 'f', 0));
    const QVector<ToolChange> changes = findToolChanges(m_file.job);
    if (!changes.isEmpty()) {
        QStringList tools;
        for (const ToolChange &tc : changes)
            tools << (tc.tool >= 0 ? QStringLiteral("T%1").arg(tc.tool) : tr("T?")) + (tc.beforeMotion ? tr(" (start)") : QString());
        m_console->appendMessage(GrblController::MessageKind::Info,
                                 tr("%n tool change(s) (M6): %1", nullptr, int(changes.size())).arg(tools.join(QStringLiteral(", "))));
    }
    for (const QString &w : std::as_const(m_file.toolpath.warnings))
        m_console->appendMessage(GrblController::MessageKind::Warning, tr("Preview: %1").arg(w));
    updateActions();
}

void MainWindow::applyEditor()
{
    if (m_runner->fileRunActive() || m_loader.isRunning() || !m_editor->isEditable())
        return;
    const QString name = m_editor->name().isEmpty() ? tr("Untitled") : m_editor->name();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    LoadedFile lf = parseFile(m_editor->path(), name, m_editor->lines());
    QApplication::restoreOverrideCursor();
    showLoaded(std::move(lf), true);
}

bool MainWindow::applyEditorIfNeeded()
{
    if (m_editor->hasUnappliedChanges())
        applyEditor();
    return !m_editor->hasUnappliedChanges();
}

void MainWindow::newProgram()
{
    if (m_runner->fileRunActive() || m_loader.isRunning())
        return;
    if (!m_editor->maybeSave(tr("Save the changes before starting a new program?")))
        return;
    showLoaded(parseFile(QString(), tr("Untitled"), {QString()}));
    m_editor->setFocus();
}

void MainWindow::updateWindowTitle()
{
    if (m_file.name.isEmpty() && m_editor->name().isEmpty()) {
        setWindowTitle(tr("qt-cnc"));
        return;
    }
    const QString name = m_editor->name().isEmpty() ? m_file.name : m_editor->name();
    setWindowTitle(tr("%1%2 - qt-cnc").arg(name, m_editor->isModified() ? QStringLiteral("*") : QString()));
}

void MainWindow::dragEnterEvent(QDragEnterEvent *e)
{
    if (e->mimeData()->hasUrls() && m_ctl->jobState() == GrblController::JobState::Idle)
        e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *e)
{
    const QList<QUrl> urls = e->mimeData()->urls();
    if (!urls.isEmpty() && urls.first().isLocalFile())
        openFile(urls.first().toLocalFile());
}

// ---------------------------------------------------------------------------
// Jobs
// ---------------------------------------------------------------------------

void MainWindow::applyRunnerOptions()
{
    QSettings s;
    JobRunner::Options o;
    o.toolChange = JobRunner::ToolChangePolicy(s.value(QStringLiteral("toolchange/policy"), 0).toInt());
    o.spindleDelaySec = s.value(QStringLiteral("toolchange/spindleDelay"), 4).toDouble();
    o.pauseBeforeFirstMotion = s.value(QStringLiteral("toolchange/firstTool"), false).toBool();
    m_runner->setOptions(o);
}

void MainWindow::buildToolChangeMenu(QMenu *menu)
{
    QSettings s;
    auto *group = new QActionGroup(menu);
    const std::pair<QString, JobRunner::ToolChangePolicy> policies[] = {
        {tr("Pause and Prompt (recommended)"), JobRunner::ToolChangePolicy::Pause},
        {tr("Send M6 to the Controller"), JobRunner::ToolChangePolicy::SendToController},
        {tr("Ignore M6"), JobRunner::ToolChangePolicy::Ignore},
    };
    const int current = s.value(QStringLiteral("toolchange/policy"), 0).toInt();
    for (const auto &[label, policy] : policies) {
        QAction *a = menu->addAction(label);
        a->setCheckable(true);
        a->setChecked(int(policy) == current);
        group->addAction(a);
        const int value = int(policy);
        connect(a, &QAction::triggered, this, [this, value] {
            QSettings().setValue(QStringLiteral("toolchange/policy"), value);
            applyRunnerOptions();
        });
    }
    menu->actions().at(1)->setToolTip(tr("For grblHAL boards configured to handle tool changes themselves ($341)"));
    menu->setToolTipsVisible(true);
    menu->addSeparator();
    QAction *first = menu->addAction(tr("Also Pause for an M6 Before the First Move"));
    first->setCheckable(true);
    first->setChecked(s.value(QStringLiteral("toolchange/firstTool"), false).toBool());
    first->setToolTip(tr("Most CAM files select the first tool before moving; by default that tool is assumed to be fitted"));
    connect(first, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("toolchange/firstTool"), on);
        applyRunnerOptions();
    });
    menu->addAction(tr("Spindle Spin-up Wait..."), this, [this] {
        bool ok = false;
        const double v = QInputDialog::getDouble(this, tr("Spindle Spin-up Wait"),
                                                 tr("Seconds to wait after restarting the spindle\n(after a tool change or when starting from a line):"),
                                                 QSettings().value(QStringLiteral("toolchange/spindleDelay"), 4).toDouble(), 0, 60, 1, &ok);
        if (ok) {
            QSettings().setValue(QStringLiteral("toolchange/spindleDelay"), v);
            applyRunnerOptions();
        }
    });
}

void MainWindow::runJob()
{
    if (!applyEditorIfNeeded() || m_file.job.isEmpty())
        return;
    beginFileRun(0, {});
}

bool MainWindow::beginFileRun(int startIndex, const QStringList &preamble)
{
    applyRunnerOptions();
    const int startSource = startIndex > 0 && startIndex < m_file.job.lines.size() ? m_file.job.lines.at(startIndex).sourceLine : 0;
    m_view->setHighlightedLines(-1, -1);
    m_view->startTracking(startSource);
    if (!m_runner->startFile(m_file.job, startIndex, preamble)) {
        m_view->finishTracking(false);
        updateActions();
        return false;
    }
    m_jobStartedAt = QDateTime::currentDateTime();
    m_jobName = m_file.name;
    m_console->appendMessage(GrblController::MessageKind::Info,
                             startIndex > 0 ? tr("Job started: %1 from line %2").arg(m_jobName).arg(startSource + 1)
                                            : tr("Job started: %1").arg(m_jobName));
    m_lastSourceLine = -1;
    m_progress->setMaximum(std::max(1, m_runner->fileLinesTotal()));
    m_progress->setValue(0);
    m_jobTimer->start();
    updateJobStatus();
    updateActions();
    return true;
}

void MainWindow::startFromLine()
{
    const int hint = m_resumeHint;
    if (!applyEditorIfNeeded() || m_file.job.isEmpty())
        return;
    m_resumeHint = hint;
    StartFromLineDialog dlg(m_file.job, std::max(0, m_resumeHint), this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    beginFileRun(dlg.startIndex(), dlg.preamble());
}

void MainWindow::updateJobStatus()
{
    using J = GrblController::JobState;
    if (!m_runner->fileRunActive()) {
        m_jobTimer->stop();
        if (m_runner->programActive())
            m_jobLabel->setText(tr("Running %1").arg(m_runner->programName()));
        return;
    }
    const int total = m_runner->fileLinesTotal();
    const int done = m_runner->fileLinesDone();
    const qint64 elapsed = m_runner->fileElapsedMs();
    QString text = tr("%1  %2 / %3 lines").arg(formatDuration(elapsed)).arg(done).arg(total);
    if (done > 50 && done < total && !m_runner->inToolChange()) {
        const qint64 remaining = qint64(double(elapsed) / done * (total - done));
        text += tr("  ~%1 left").arg(formatDuration(remaining));
    }
    const J js = m_ctl->jobState();
    if (m_runner->inToolChange()) {
        const int t = m_runner->pendingTool();
        text = (t >= 0 ? tr("TOOL CHANGE T%1  ").arg(t) : tr("TOOL CHANGE  ")) + text;
    } else if (js == J::Paused) {
        text = tr("PAUSED  ") + text;
    } else if (js == J::Stopping) {
        text = tr("STOPPING  ") + text;
    }
    m_jobLabel->setText(text);
}

void MainWindow::onToolChange(int tool, int sourceLine)
{
    m_console->appendMessage(GrblController::MessageKind::Warning,
                             (tool >= 0 ? tr("Tool change: fit T%1 (line %2)").arg(tool).arg(sourceLine + 1)
                                        : tr("Tool change at line %1").arg(sourceLine + 1))
                                 + tr(" - spindle and coolant switched off"));
    if (m_toolDialog)
        m_toolDialog->close();
    m_toolDialog = new ToolChangeDialog(m_ctl, m_runner, tool, m_file.tools.value(tool), sourceLine, this);
    m_toolDialog->addActions({m_stopAct, m_pauseAct}); // Esc / Space work there too
    m_toolDialog->show();
    m_toolDialog->raise();
    QApplication::alert(this);
    updateActions();
    updateJobStatus();
}

void MainWindow::onFileFinished(bool completed, const QString &reason, qint64 elapsedMs)
{
    m_jobTimer->stop();
    if (m_toolDialog)
        m_toolDialog->close();
    m_view->finishTracking(completed);
    m_editor->setRunningLine(-1);
    updateActions();
    JobHistory::record({m_jobName, m_jobStartedAt, QDateTime::currentDateTime(), completed, completed ? tr("Completed") : reason, elapsedMs});
    m_resumeHint = completed ? -1 : m_lastSourceLine;
    if (completed) {
        m_console->appendMessage(GrblController::MessageKind::Success, tr("Job completed in %1").arg(formatDuration(elapsedMs)));
        m_progress->setValue(m_progress->maximum());
        m_jobLabel->setText(tr("Completed in %1").arg(formatDuration(elapsedMs)));
        auto *box = new QMessageBox(QMessageBox::Information, tr("Job complete"),
                                    tr("%1 finished in %2.").arg(m_jobName, formatDuration(elapsedMs)),
                                    QMessageBox::Ok, this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
    } else {
        m_jobLabel->setText(tr("Job ended: %1").arg(reason));
        if (m_lastSourceLine >= 0)
            m_console->appendMessage(GrblController::MessageKind::Info,
                                     tr("The job got to about line %1. File > Start From Line can continue from there.").arg(m_lastSourceLine + 1));
    }
}

void MainWindow::runMacro(const Macro &macro)
{
    m_console->appendMessage(GrblController::MessageKind::Info, tr("Running macro \"%1\"").arg(macro.title));
    if (!m_runner->runProgram(tr("Macro \"%1\"").arg(macro.title), macro.gcode.split(QLatin1Char('\n')))) {
        m_console->appendMessage(GrblController::MessageKind::Warning,
                                 tr("Can't run the macro \"%1\" now (the machine must be idle).").arg(macro.title));
        return;
    }
    updateJobStatus();
    updateActions();
}

void MainWindow::gotoWorkZeroSafe()
{
    QStringList lines = {QStringLiteral("G21 G90")};
    if (m_ctl->status().wpos[2] < 5)
        lines << QStringLiteral("G0 Z5");
    lines << QStringLiteral("G0 X0 Y0") << QStringLiteral("G0 Z0");
    if (m_runner->runProgram(tr("Go to work zero"), lines))
        updateActions();
}

void MainWindow::openProbe()
{
    if (!m_probeDialog) {
        m_probeDialog = new ProbeDialog(m_ctl, m_runner, this);
        m_probeDialog->addActions({m_stopAct, m_pauseAct}); // Esc stops a running probe, as in the main window
    }
    m_probeDialog->show();
    m_probeDialog->raise();
    m_probeDialog->activateWindow();
}

void MainWindow::openSurfacing()
{
    SurfacingDialog dlg(this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    const Surfacing::Params p = dlg.params();
    loadGenerated(tr("Surfacing %1 x %2 mm").arg(p.width).arg(p.length), Surfacing::generate(p));
}

void MainWindow::openSettings()
{
    SettingsDialog dlg(m_ctl, this);
    dlg.exec();
}

void MainWindow::openShortcuts()
{
    ShortcutsDialog dlg(m_shortcuts, this);
    dlg.exec();
}

void MainWindow::onCommandError(int code, const QString &desc, const QString &command, int jobLine)
{
    if (jobLine < 0 || m_ctl->jobState() != GrblController::JobState::Paused)
        return;
    QMessageBox box(QMessageBox::Warning, tr("Error during job"),
                    tr("The controller rejected line %1:\n\n    %2\n\nerror:%3 - %4\n\n"
                       "The job is paused (feed hold). Lines already buffered by the controller, including "
                       "spindle or coolant commands, may still have been executed.\n\n"
                       "Resume skips the rejected line and continues with the rest of the file - "
                       "only do that if the line was harmless. Otherwise stop the job.")
                        .arg(jobLine + 1).arg(command).arg(code).arg(desc),
                    QMessageBox::NoButton, this);
    QPushButton *resume = box.addButton(tr("Resume"), QMessageBox::AcceptRole);
    QPushButton *stop = box.addButton(tr("Stop job"), QMessageBox::RejectRole);
    box.setDefaultButton(stop);
    box.exec();
    if (m_ctl->jobState() != GrblController::JobState::Paused)
        return; // something else happened meanwhile (e.g. alarm, disconnect)
    if (box.clickedButton() == resume)
        m_ctl->resumeJob();
    else
        m_ctl->stopJob();
}

// ---------------------------------------------------------------------------

void MainWindow::showAbout()
{
    QMessageBox::about(this, tr("About qt-cnc"),
                       tr("<h3>qt-cnc %1</h3>"
                          "<p>A native Qt controller for Grbl 1.1 and grblHAL CNC machines.</p>"
                          "<p>Based on <a href=\"https://github.com/OpenBuilds/OpenBuilds-CONTROL\">OpenBuilds CONTROL</a> "
                          "and distributed under the same GNU GPL v3 / AGPL v3 terms.</p>"
                          "<p>Built with Qt %2.</p>")
                           .arg(QApplication::applicationVersion(), QString::fromLatin1(qVersion())));
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    if (!m_editor->maybeSave(tr("Save the changes before quitting?"))) {
        e->ignore();
        return;
    }
    if (m_ctl->jobState() != GrblController::JobState::Idle || m_runner->fileRunActive()) {
        if (QMessageBox::warning(this, tr("Quit"), tr("A job is running. Quitting will stop it. Quit anyway?"),
                                 QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
            e->ignore();
            return;
        }
        m_ctl->stopJob();
        m_runner->abortToolChange();
    }
    QSettings s;
    s.setValue(QStringLiteral("window/geometry"), saveGeometry());
    s.setValue(QStringLiteral("window/state"), saveState());
    m_ctl->disconnectFromController();
    e->accept();
}
