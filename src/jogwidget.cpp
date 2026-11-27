#include "jogwidget.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSettings>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace {
const double kSteps[] = {0.1, 1, 10, 100};
}

JogWidget::JogWidget(GrblController *ctl, QWidget *parent)
    : QWidget(parent)
    , m_ctl(ctl)
{
    QSettings settings;

    // XY pad + Z column
    auto *pad = new QGridLayout;
    pad->setSpacing(4);
    pad->addWidget(makeJogButton(QStringLiteral("↖"), tr("X- Y+"), {-1, 1, 0, 0}), 0, 0);
    pad->addWidget(makeJogButton(QStringLiteral("Y+"), tr("Y+"), {0, 1, 0, 0}), 0, 1);
    pad->addWidget(makeJogButton(QStringLiteral("↗"), tr("X+ Y+"), {1, 1, 0, 0}), 0, 2);
    pad->addWidget(makeJogButton(QStringLiteral("X-"), tr("X-"), {-1, 0, 0, 0}), 1, 0);
    pad->addWidget(makeJogButton(QStringLiteral("X+"), tr("X+"), {1, 0, 0, 0}), 1, 2);
    pad->addWidget(makeJogButton(QStringLiteral("↙"), tr("X- Y-"), {-1, -1, 0, 0}), 2, 0);
    pad->addWidget(makeJogButton(QStringLiteral("Y-"), tr("Y-"), {0, -1, 0, 0}), 2, 1);
    pad->addWidget(makeJogButton(QStringLiteral("↘"), tr("X+ Y-"), {1, -1, 0, 0}), 2, 2);

    auto *stop = new QToolButton(this);
    stop->setText(QStringLiteral("■"));
    stop->setToolTip(tr("Cancel jog"));
    stop->setMinimumSize(52, 52);
    stop->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    connect(stop, &QToolButton::clicked, this, [this] { m_ctl->jogCancel(); });
    m_buttons << stop;
    pad->addWidget(stop, 1, 1);

    pad->addWidget(makeJogButton(QStringLiteral("Z+"), tr("Z+"), {0, 0, 1, 0}), 0, 4);
    pad->addWidget(makeJogButton(QStringLiteral("Z-"), tr("Z-"), {0, 0, -1, 0}), 2, 4);
    pad->setColumnMinimumWidth(3, 10);

    m_aAxis = new QWidget(this);
    auto *aLay = new QVBoxLayout(m_aAxis);
    aLay->setContentsMargins(0, 0, 0, 0);
    aLay->addWidget(makeJogButton(QStringLiteral("A+"), tr("A+"), {0, 0, 0, 1}));
    aLay->addWidget(makeJogButton(QStringLiteral("A-"), tr("A-"), {0, 0, 0, -1}));
    pad->addWidget(m_aAxis, 0, 5, 3, 1);
    m_aAxis->hide();

    // Step size
    m_steps = new QButtonGroup(this);
    auto *stepRow = new QHBoxLayout;
    stepRow->addWidget(new QLabel(tr("Step (mm):"), this));
    const int savedStep = settings.value(QStringLiteral("jog/step"), 2).toInt();
    for (int i = 0; i < 4; ++i) {
        auto *b = new QToolButton(this);
        b->setText(QString::number(kSteps[i]));
        b->setCheckable(true);
        b->setChecked(i == savedStep);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        m_steps->addButton(b, i);
        stepRow->addWidget(b);
    }
    connect(m_steps, &QButtonGroup::idClicked, this, [](int id) { QSettings().setValue(QStringLiteral("jog/step"), id); });

    // Speed
    m_rate = new QSlider(Qt::Horizontal, this);
    m_rate->setRange(5, 100);
    m_rate->setSingleStep(5);
    m_rate->setPageStep(10);
    m_rate->setValue(settings.value(QStringLiteral("jog/rate"), 50).toInt());
    m_rateLabel = new QLabel(this);
    m_rateLabel->setMinimumWidth(150);
    connect(m_rate, &QSlider::valueChanged, this, [this](int v) {
        QSettings().setValue(QStringLiteral("jog/rate"), v);
        updateRateLabel();
    });
    auto *rateRow = new QHBoxLayout;
    rateRow->addWidget(new QLabel(tr("Speed:"), this));
    rateRow->addWidget(m_rate, 1);
    rateRow->addWidget(m_rateLabel);

    m_continuous = new QCheckBox(tr("Continuous (press and hold)"), this);
    m_continuous->setChecked(settings.value(QStringLiteral("jog/continuous"), false).toBool());
    connect(m_continuous, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue(QStringLiteral("jog/continuous"), on); });

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(6, 6, 6, 6);
    lay->addLayout(pad);
    lay->addLayout(stepRow);
    lay->addLayout(rateRow);
    lay->addWidget(m_continuous);
    lay->addStretch();

    connect(m_ctl, &GrblController::settingsChanged, this, &JogWidget::updateRateLabel);
    connect(m_ctl, &GrblController::connectionChanged, this, &JogWidget::updateEnabled);
    connect(m_ctl, &GrblController::jobStateChanged, this, &JogWidget::updateEnabled);
    connect(m_ctl, &GrblController::statusChanged, this, [this](const MachineStatus &s) {
        m_aAxis->setVisible(s.axisCount >= 4);
        updateEnabled();
        if (m_cancelSent && s.state != QLatin1String("Jog") && m_ctl->bytesInFlight() == 0) {
            m_cancelSent = false;
            m_active = {};
        }
        reconcile();
    });
    updateRateLabel();
    updateEnabled();
}

QToolButton *JogWidget::makeJogButton(const QString &text, const QString &tip, Dirs dir)
{
    auto *b = new QToolButton(this);
    b->setText(text);
    b->setToolTip(tip);
    b->setMinimumSize(52, 52);
    b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    QFont f = b->font();
    f.setBold(true);
    f.setPointSizeF(f.pointSizeF() * 1.2);
    b->setFont(f);
    connect(b, &QToolButton::pressed, this, [this, dir] { pressed(dir); });
    connect(b, &QToolButton::released, this, &JogWidget::released);
    m_buttons << b;
    return b;
}

double JogWidget::stepSize() const
{
    const int id = m_steps->checkedId();
    return kSteps[id >= 0 ? id : 2];
}

double JogWidget::feedFor(const std::array<int, 4> &dir) const
{
    // Like OpenBuilds CONTROL: jog speed is a percentage of the axis max rate
    // ($110..$113). Multi-axis jogs use the slowest participating axis.
    const double fallback[4] = {4000, 4000, 2000, 2000};
    double feed = 1e9;
    for (int i = 0; i < 4; ++i) {
        if (dir[i] != 0)
            feed = std::min(feed, m_ctl->setting(110 + i, fallback[i]));
    }
    if (feed >= 1e9)
        feed = fallback[0];
    return std::max(1.0, std::round(feed * m_rate->value() / 100.0));
}

bool JogWidget::isContinuous() const
{
    return m_continuous->isChecked();
}

void JogWidget::setContinuous(bool on)
{
    m_continuous->setChecked(on);
}

void JogWidget::changeStep(int delta)
{
    const int id = std::clamp((m_steps->checkedId() >= 0 ? m_steps->checkedId() : 2) + delta, 0, 3);
    m_steps->button(id)->setChecked(true);
    QSettings().setValue(QStringLiteral("jog/step"), id);
}

void JogWidget::changeRate(int deltaPct)
{
    m_rate->setValue(m_rate->value() + deltaPct);
}

bool JogWidget::jogAllowed() const
{
    return m_ctl->isReady() && m_ctl->jobState() == GrblController::JobState::Idle && !m_ctl->isAlarm();
}

void JogWidget::stepJog(const Dirs &dir)
{
    if (!jogAllowed())
        return;
    const double s = stepSize();
    m_ctl->jog(dir[0] * s, dir[1] * s, dir[2] * s, dir[3] * s, feedFor(dir));
}

void JogWidget::setHeld(const Dirs &dir)
{
    m_desired = dir;
    reconcile();
}

void JogWidget::reconcile()
{
    static const Dirs none{};
    if (m_desired == m_active)
        return;
    if (m_active != none) {
        // Stop the current jog first; a new one starts once it has stopped.
        if (!m_cancelSent) {
            m_cancelSent = true;
            m_ctl->jogCancel();
        }
        return;
    }
    if (m_desired == none || !jogAllowed() || m_ctl->status().state != QLatin1String("Idle"))
        return; // retried on the next status report
    m_active = m_desired;
    m_ctl->jogContinuous(m_desired, feedFor(m_desired));
}

void JogWidget::pressed(const Dirs &dir)
{
    if (!m_ctl->isReady())
        return;
    if (m_continuous->isChecked())
        setHeld(dir);
    else
        stepJog(dir);
}

void JogWidget::released()
{
    if (m_desired != Dirs{} || m_active != Dirs{})
        setHeld({});
}

void JogWidget::updateRateLabel()
{
    m_rateLabel->setText(tr("%1% (XY %2, Z %3 mm/min)")
                             .arg(m_rate->value())
                             .arg(feedFor({1, 1, 0, 0}))
                             .arg(feedFor({0, 0, 1, 0})));
}

void JogWidget::updateEnabled()
{
    const bool on = m_ctl->isReady() && m_ctl->jobState() == GrblController::JobState::Idle && !m_ctl->isAlarm();
    for (QToolButton *b : std::as_const(m_buttons)) {
        if (b->isEnabled() != on)
            b->setEnabled(on);
    }
    if (!on && (m_desired != Dirs{} || m_active != Dirs{})) {
        m_desired = {};
        if (m_active != Dirs{} && !m_cancelSent && m_ctl->isReady()) {
            m_cancelSent = true;
            m_ctl->jogCancel();
        }
        if (!m_ctl->isReady()) {
            m_active = {};
            m_cancelSent = false;
        }
    }
}
