#include "overridewidget.h"

#include <QButtonGroup>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

OverrideWidget::OverrideWidget(GrblController *ctl, QWidget *parent)
    : QWidget(parent)
    , m_ctl(ctl)
{
    auto *grid = new QGridLayout;
    grid->setColumnStretch(1, 1);
    setupControl(m_feed, tr("Feed"), &GrblController::setFeedOverride, grid, 0);
    setupControl(m_spindle, tr("Spindle"), &GrblController::setSpindleOverride, grid, 1);

    m_rapid = new QButtonGroup(this);
    auto *rapidRow = new QHBoxLayout;
    const int rapids[] = {25, 50, 100};
    for (int pct : rapids) {
        auto *b = new QToolButton(this);
        b->setText(QStringLiteral("%1%").arg(pct));
        b->setCheckable(true);
        b->setChecked(pct == 100);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        m_rapid->addButton(b, pct);
        rapidRow->addWidget(b);
    }
    connect(m_rapid, &QButtonGroup::idClicked, this, [this](int pct) { m_ctl->setRapidOverride(pct); });
    grid->addWidget(new QLabel(tr("Rapid"), this), 2, 0);
    grid->addLayout(rapidRow, 2, 1, 1, 3);

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(6, 6, 6, 6);
    lay->addLayout(grid);
    lay->addStretch();

    connect(m_ctl, &GrblController::statusChanged, this, &OverrideWidget::updateStatus);
    connect(m_ctl, &GrblController::connectionChanged, this, &OverrideWidget::updateEnabled);
    updateEnabled();
}

void OverrideWidget::setupControl(Control &c, const QString &name, void (GrblController::*setter)(int), QGridLayout *grid, int row)
{
    c.slider = new QSlider(Qt::Horizontal, this);
    c.slider->setRange(10, 200);
    c.slider->setValue(100);
    c.slider->setPageStep(10);
    c.slider->setTickInterval(10);
    c.slider->setTickPosition(QSlider::TicksBelow);
    c.value = new QLabel(QStringLiteral("100%"), this);
    c.value->setMinimumWidth(48);
    c.value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    auto *reset = new QToolButton(this);
    reset->setText(QStringLiteral("100%"));
    reset->setToolTip(tr("Reset %1 override").arg(name.toLower()));

    c.debounce = new QTimer(this);
    c.debounce->setSingleShot(true);
    c.debounce->setInterval(150);

    Control *cp = &c;
    connect(c.slider, &QSlider::valueChanged, this, [cp](int v) {
        cp->value->setText(QStringLiteral("%1%").arg(v));
        cp->lastUserChange.restart();
        cp->debounce->start();
    });
    connect(c.debounce, &QTimer::timeout, this, [this, cp, setter] {
        (m_ctl->*setter)(cp->slider->value());
    });
    connect(reset, &QToolButton::clicked, this, [cp] { cp->slider->setValue(100); });

    grid->addWidget(new QLabel(name, this), row, 0);
    grid->addWidget(c.slider, row, 1);
    grid->addWidget(c.value, row, 2);
    grid->addWidget(reset, row, 3);
}

void OverrideWidget::updateStatus(const MachineStatus &s)
{
    // Reflect the controller's values unless the user is adjusting them.
    auto sync = [](Control &c, int v) {
        if (c.slider->isSliderDown() || c.debounce->isActive()
            || (c.lastUserChange.isValid() && c.lastUserChange.elapsed() < 1500))
            return;
        if (c.slider->value() != v) {
            const QSignalBlocker block(c.slider);
            c.slider->setValue(v);
            c.value->setText(QStringLiteral("%1%").arg(v));
        }
    };
    sync(m_feed, s.feedOverride);
    sync(m_spindle, s.spindleOverride);
    if (QAbstractButton *b = m_rapid->button(s.rapidOverride))
        b->setChecked(true);
}

void OverrideWidget::updateEnabled()
{
    setEnabled(m_ctl->isReady());
    if (!m_ctl->isReady()) {
        for (Control *c : {&m_feed, &m_spindle}) {
            const QSignalBlocker block(c->slider);
            c->slider->setValue(100);
            c->value->setText(QStringLiteral("100%"));
        }
        if (QAbstractButton *b = m_rapid->button(100))
            b->setChecked(true);
    }
}
