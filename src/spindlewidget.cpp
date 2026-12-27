#include "spindlewidget.h"

#include "jobplanner.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSettings>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>

namespace {
constexpr char kSpindleStopOverride = char(0x9E);
constexpr char kFloodToggle = char(0xA0);
constexpr char kMistToggle = char(0xA1);

QToolButton *makeButton(const QString &text, const QString &tip, QWidget *parent, bool checkable = false)
{
    auto *b = new QToolButton(parent);
    b->setText(text);
    b->setToolTip(tip);
    b->setCheckable(checkable);
    b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    b->setMinimumHeight(28);
    return b;
}
} // namespace

SpindleWidget::SpindleWidget(GrblController *ctl, QWidget *parent)
    : QWidget(parent)
    , m_ctl(ctl)
{
    m_rpm = new QSpinBox(this);
    m_rpm->setSuffix(tr(" RPM"));
    m_rpm->setRange(0, 1000);
    m_rpm->setSingleStep(100);
    m_rpm->setAccelerated(true);
    m_rpm->setKeyboardTracking(false);
    m_rpm->setToolTip(tr("Spindle speed used by CW / CCW (S word)"));
    m_set = makeButton(tr("Set"), tr("Change the speed of the running spindle"), this);
    m_set->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    m_cw = makeButton(tr("CW"), tr("Start the spindle clockwise (M3)"), this, true);
    m_ccw = makeButton(tr("CCW"), tr("Start the spindle counter-clockwise (M4)"), this, true);
    m_stop = makeButton(tr("Stop"), tr("Stop the spindle (M5)"), this);
    m_flood = makeButton(tr("Flood"), tr("Flood coolant (M8)"), this, true);
    m_mist = makeButton(tr("Mist"), tr("Mist coolant (M7)"), this, true);

    m_state = new QLabel(this);
    m_state->setTextFormat(Qt::PlainText);
    m_note = new QLabel(this);
    m_note->setWordWrap(true);
    {
        QPalette pal = m_note->palette();
        pal.setColor(QPalette::WindowText, pal.color(QPalette::PlaceholderText));
        m_note->setPalette(pal);
    }

    auto *grid = new QGridLayout;
    grid->setColumnStretch(1, 1);
    grid->addWidget(new QLabel(tr("Speed"), this), 0, 0);
    auto *speedRow = new QHBoxLayout;
    speedRow->addWidget(m_rpm, 1);
    speedRow->addWidget(m_set);
    grid->addLayout(speedRow, 0, 1);

    grid->addWidget(new QLabel(tr("Spindle"), this), 1, 0);
    auto *spinRow = new QHBoxLayout;
    spinRow->addWidget(m_cw);
    spinRow->addWidget(m_ccw);
    spinRow->addWidget(m_stop);
    grid->addLayout(spinRow, 1, 1);

    grid->addWidget(new QLabel(tr("Coolant"), this), 2, 0);
    auto *coolRow = new QHBoxLayout;
    coolRow->addWidget(m_flood);
    coolRow->addWidget(m_mist);
    grid->addLayout(coolRow, 2, 1);

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(6, 6, 6, 6);
    lay->addLayout(grid);
    lay->addWidget(m_state);
    lay->addWidget(m_note);
    lay->addStretch();

    m_rpm->setValue(QSettings().value(QStringLiteral("spindle/rpm"), 0).toInt());
    connect(m_rpm, &QSpinBox::valueChanged, this, [](int v) { QSettings().setValue(QStringLiteral("spindle/rpm"), v); });
    connect(m_rpm, &QSpinBox::editingFinished, this, [this] {
        if (m_mode == Mode::Manual && m_dir != 0 && m_rpm->hasFocus())
            applySpeed();
    });
    connect(m_set, &QToolButton::clicked, this, &SpindleWidget::applySpeed);
    // The checkable buttons only show state; clicks act and the state follows
    // from the controller.
    connect(m_cw, &QToolButton::clicked, this, [this] { start(+1); });
    connect(m_ccw, &QToolButton::clicked, this, [this] { start(-1); });
    connect(m_stop, &QToolButton::clicked, this, &SpindleWidget::stop);
    connect(m_flood, &QToolButton::clicked, this, [this] { toggleCoolant(true); });
    connect(m_mist, &QToolButton::clicked, this, [this] { toggleCoolant(false); });

    connect(m_ctl, &GrblController::statusChanged, this, &SpindleWidget::updateFromStatus);
    connect(m_ctl, &GrblController::modalStateChanged, this, &SpindleWidget::updateFromModal);
    connect(m_ctl, &GrblController::settingsChanged, this, &SpindleWidget::updateRange);
    connect(m_ctl, &GrblController::connectionChanged, this, [this] {
        m_dir = 0;
        m_floodOn = m_mistOn = false;
        m_programmed = 0;
        m_lastAccessories.clear();
        m_stopOverride = false;
        updateRange();
        updateUi();
    });
    updateRange();
    updateUi();
}

void SpindleWidget::setMode(Mode mode)
{
    if (mode != Mode::JobHeld)
        m_stopOverride = false;
    if (m_mode == mode)
        return;
    m_mode = mode;
    updateUi();
}

bool SpindleWidget::holdComplete() const
{
    const MachineStatus &s = m_ctl->status();
    return s.state == QLatin1String("Hold") && s.subState == 0;
}

bool SpindleWidget::laserMode() const
{
    return m_ctl->setting(32, 0) == 1;
}

void SpindleWidget::start(int dir)
{
    if (m_mode != Mode::Manual)
        return updateUi();
    m_ctl->sendCommand(QStringLiteral("%1 S%2").arg(dir > 0 ? QStringLiteral("M3") : QStringLiteral("M4")).arg(m_rpm->value()));
    refreshModal();
}

void SpindleWidget::stop()
{
    if (m_mode == Mode::Manual || m_mode == Mode::ToolChange) {
        m_ctl->sendCommand(QStringLiteral("M5"));
        refreshModal();
    } else if (m_mode == Mode::JobHeld && holdComplete()) {
        m_ctl->sendRealtime(kSpindleStopOverride);
        m_stopOverride = !m_stopOverride;
    }
    updateUi();
}

void SpindleWidget::applySpeed()
{
    if (m_mode != Mode::Manual || m_dir == 0)
        return;
    m_ctl->sendCommand(QStringLiteral("S%1").arg(m_rpm->value()));
    refreshModal();
}

void SpindleWidget::toggleCoolant(bool flood)
{
    switch (m_mode) {
    case Mode::Manual:
    case Mode::ToolChange: {
        // M9 turns both off, so turning one off means restoring the other.
        const bool floodOn = flood ? !m_floodOn : m_floodOn;
        const bool mistOn = flood ? m_mistOn : !m_mistOn;
        QStringList words;
        if ((flood && !floodOn) || (!flood && !mistOn))
            words << QStringLiteral("M9");
        if (mistOn)
            words << QStringLiteral("M7");
        if (floodOn)
            words << QStringLiteral("M8");
        // One M-word per modal group per block: send them as separate lines.
        m_ctl->sendCommand(words.join(QLatin1Char('\n')));
        refreshModal();
        break;
    }
    case Mode::JobRunning:
    case Mode::JobHeld:
        m_ctl->sendRealtime(flood ? kFloodToggle : kMistToggle);
        break;
    case Mode::Disabled:
        break;
    }
    updateUi(); // restore the button's check state until the controller reports
}

void SpindleWidget::refreshModal()
{
    // [GC:] shows the new state at once; A: in the status report can lag.
    m_ctl->query(QStringLiteral("$G"), this, [](bool, int, const QStringList &) {});
}

void SpindleWidget::updateRange()
{
    const int max = int(std::lround(m_ctl->setting(30, 1000)));
    const bool laser = laserMode();
    m_rpm->setMaximum(std::max(1, max));
    m_rpm->setSuffix(laser ? tr(" S") : tr(" RPM"));
    if (QSettings().value(QStringLiteral("spindle/rpm")).isNull() && m_ctl->isReady())
        m_rpm->setValue(max);
    updateUi();
}

void SpindleWidget::updateFromStatus(const MachineStatus &s)
{
    if (s.accessories != m_lastAccessories) {
        m_lastAccessories = s.accessories;
        m_dir = s.accessories.contains(QLatin1Char('S')) ? 1 : s.accessories.contains(QLatin1Char('C')) ? -1 : 0;
        m_floodOn = s.accessories.contains(QLatin1Char('F'));
        m_mistOn = s.accessories.contains(QLatin1Char('M'));
    }
    updateUi();
}

void SpindleWidget::updateFromModal(const QString &gc)
{
    const ModalState m = parseModalReport(gc);
    m_dir = m.spindle == QLatin1String("M3") ? 1 : m.spindle == QLatin1String("M4") ? -1 : 0;
    m_floodOn = m.flood;
    m_mistOn = m.mist;
    m_programmed = m.speed;
    updateUi();
}

void SpindleWidget::updateUi()
{
    const bool ready = m_ctl->isReady() && m_mode != Mode::Disabled;
    const bool manual = m_mode == Mode::Manual;
    const bool held = m_mode == Mode::JobHeld;

    m_rpm->setEnabled(ready);
    m_set->setEnabled(manual && m_dir != 0);
    m_cw->setEnabled(manual);
    m_ccw->setEnabled(manual);
    m_stop->setEnabled(manual || m_mode == Mode::ToolChange || (held && holdComplete()));
    m_flood->setEnabled(ready);
    m_mist->setEnabled(ready);

    m_cw->setChecked(m_dir > 0);
    m_ccw->setChecked(m_dir < 0);
    m_flood->setChecked(m_floodOn);
    m_mist->setChecked(m_mistOn);

    if (held) {
        m_stop->setText(m_stopOverride ? tr("Restart") : tr("Stop"));
        m_stop->setToolTip(m_stopOverride ? tr("Restart the spindle now (it also restarts when the job resumes)")
                                          : tr("Stop the spindle while the job is held; it restarts when the job resumes"));
    } else {
        m_stop->setText(tr("Stop"));
        m_stop->setToolTip(tr("Stop the spindle (M5)"));
    }

    if (!m_ctl->isReady()) {
        m_state->setText(tr("Not connected"));
    } else {
        const MachineStatus &s = m_ctl->status();
        QString text = m_dir > 0 ? tr("Running CW") : m_dir < 0 ? tr("Running CCW") : tr("Stopped");
        if (m_dir != 0 || s.spindle > 0)
            text += tr(" - %1 %2").arg(std::lround(s.spindle)).arg(laserMode() ? tr("S") : tr("RPM"));
        if (s.spindleOverride != 100)
            text += tr(" (override %1%)").arg(s.spindleOverride);
        m_state->setText(text);
    }

    QString note;
    if (m_ctl->isReady() && laserMode())
        note = tr("Laser mode ($32=1): the laser only fires during G1/G2/G3 moves.");
    else if (m_mode == Mode::JobRunning)
        note = tr("Job running: use the spindle override to change speed.");
    else if (held && !holdComplete())
        note = tr("Waiting for the machine to stop...");
    else if (m_mode == Mode::ToolChange)
        note = tr("Tool change: the spindle is restarted when the job continues.");
    m_note->setText(note);
    m_note->setVisible(!note.isEmpty());
}
