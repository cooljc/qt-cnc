#include "drowidget.h"

#include <QEvent>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

struct StateStyle
{
    const char *bg;
    const char *fg;
};

StateStyle styleFor(const QString &state, bool connected)
{
    if (!connected)
        return {"#6b7280", "#ffffff"};
    if (state == QLatin1String("Idle"))
        return {"#16a34a", "#ffffff"};
    if (state == QLatin1String("Run") || state == QLatin1String("Jog") || state == QLatin1String("Home"))
        return {"#2563eb", "#ffffff"};
    if (state == QLatin1String("Hold") || state == QLatin1String("Door") || state == QLatin1String("Tool"))
        return {"#d97706", "#ffffff"};
    if (state == QLatin1String("Alarm"))
        return {"#dc2626", "#ffffff"};
    return {"#6b7280", "#ffffff"};
}

} // namespace

DroWidget::DroWidget(GrblController *ctl, QWidget *parent)
    : QWidget(parent)
    , m_ctl(ctl)
{
    m_state = new QLabel(tr("Disconnected"), this);
    m_state->setAlignment(Qt::AlignCenter);
    QFont sf = m_state->font();
    sf.setBold(true);
    sf.setPointSizeF(sf.pointSizeF() * 1.3);
    m_state->setFont(sf);
    m_state->setMinimumHeight(32);

    m_details = new QLabel(this);
    m_details->setAlignment(Qt::AlignCenter);
    m_details->setTextFormat(Qt::PlainText);

    m_grid = new QGridLayout;
    m_grid->setHorizontalSpacing(6);
    m_grid->setVerticalSpacing(2);
    m_grid->setColumnStretch(1, 1);

    m_zeroAll = new QToolButton(this);
    m_zeroAll->setText(tr("Zero all"));
    m_zeroAll->setToolTip(tr("Set the current position as work zero on all axes (G10 L20 P0)"));
    m_zeroAll->setToolButtonStyle(Qt::ToolButtonTextOnly);
    connect(m_zeroAll, &QToolButton::clicked, this, [this] { m_ctl->setWorkZero(m_axes); });

    m_gotoXY = new QToolButton(this);
    m_gotoXY->setText(tr("Go to XY zero"));
    m_gotoXY->setToolTip(tr("Rapid to X0 Y0 in work coordinates (Z does not move - check clearance first)"));
    connect(m_gotoXY, &QToolButton::clicked, this, [this] { m_ctl->gotoWorkZero(QStringLiteral("XY")); });

    auto *buttons = new QHBoxLayout;
    buttons->addWidget(m_zeroAll);
    buttons->addWidget(m_gotoXY);
    buttons->addStretch();

    auto *hint = new QLabel(tr("Double-click a position to set it."), this);
    {
        QPalette pal = hint->palette();
        pal.setColor(QPalette::WindowText, pal.color(QPalette::PlaceholderText));
        hint->setPalette(pal);
    }

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(6, 6, 6, 6);
    lay->addWidget(m_state);
    lay->addLayout(m_grid);
    lay->addWidget(m_details);
    lay->addLayout(buttons);
    lay->addWidget(hint);
    lay->addStretch();

    rebuildRows(QStringLiteral("XYZ"));
    updateStatus(m_ctl->status());

    connect(m_ctl, &GrblController::statusChanged, this, &DroWidget::updateStatus);
    connect(m_ctl, &GrblController::connectionChanged, this, [this] {
        updateEnabled();
        updateStatus(m_ctl->status());
    });
    connect(m_ctl, &GrblController::jobStateChanged, this, &DroWidget::updateEnabled);
    updateEnabled();
}

void DroWidget::rebuildRows(const QString &axes)
{
    for (const Row &r : std::as_const(m_rows)) {
        delete r.name;
        delete r.work;
        delete r.machine;
        delete r.zero;
        delete r.gotoZero;
    }
    m_rows.clear();
    m_axes = axes;

    QFont big = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    big.setPointSizeF(big.pointSizeF() * 1.9);
    big.setBold(true);
    QFont small = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    QFont axisFont = font();
    axisFont.setPointSizeF(axisFont.pointSizeF() * 1.9);
    axisFont.setBold(true);

    for (int i = 0; i < axes.size(); ++i) {
        Row r;
        r.axis = axes.at(i);
        r.name = new QLabel(QString(r.axis), this);
        r.name->setFont(axisFont);

        r.work = new QLabel(this);
        r.work->setFont(big);
        r.work->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        r.work->setToolTip(tr("Work position (double-click to set)"));
        r.work->installEventFilter(this);
        r.work->setProperty("droRow", i);

        r.machine = new QLabel(this);
        r.machine->setFont(small);
        r.machine->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        r.machine->setToolTip(tr("Machine position"));
        {
            QPalette pal = r.machine->palette();
            pal.setColor(QPalette::WindowText, pal.color(QPalette::PlaceholderText));
            r.machine->setPalette(pal);
        }

        r.zero = new QToolButton(this);
        r.zero->setText(tr("Zero"));
        r.zero->setToolTip(tr("Set %1 work zero here").arg(r.axis));
        const QChar a = r.axis;
        connect(r.zero, &QToolButton::clicked, this, [this, a] { m_ctl->setWorkZero(QString(a)); });

        r.gotoZero = new QToolButton(this);
        r.gotoZero->setText(tr("Go 0"));
        r.gotoZero->setToolTip(tr("Rapid %1 to work zero").arg(r.axis));
        connect(r.gotoZero, &QToolButton::clicked, this, [this, a] { m_ctl->gotoWorkZero(QString(a)); });

        m_grid->addWidget(r.name, i * 2, 0, 2, 1);
        m_grid->addWidget(r.work, i * 2, 1);
        m_grid->addWidget(r.machine, i * 2 + 1, 1);
        m_grid->addWidget(r.zero, i * 2, 2, 2, 1);
        m_grid->addWidget(r.gotoZero, i * 2, 3, 2, 1);
        m_rows.append(r);
    }
    updateEnabled();
}

void DroWidget::updateStatus(const MachineStatus &s)
{
    const bool connected = m_ctl->connection() == GrblController::Connection::Connected;
    QString axes = m_ctl->firmware().axisLetters;
    if (axes.isEmpty())
        axes = QStringLiteral("XYZ");
    axes = axes.left(4); // X Y Z A
    if (axes != m_axes)
        rebuildRows(axes);

    QString stateText;
    if (!connected)
        stateText = m_ctl->connection() == GrblController::Connection::Connecting ? tr("Connecting...") : tr("Disconnected");
    else
        stateText = s.subState >= 0 ? QStringLiteral("%1:%2").arg(s.state).arg(s.subState) : s.state;
    const StateStyle st = styleFor(s.state, connected);
    m_state->setText(stateText);
    m_state->setStyleSheet(QStringLiteral("background:%1; color:%2; border-radius:4px; padding:4px;").arg(st.bg, st.fg));

    for (int i = 0; i < m_rows.size(); ++i) {
        m_rows[i].work->setText(QString::number(s.wpos[i], 'f', 3));
        m_rows[i].machine->setText(QStringLiteral("M %1").arg(s.mpos[i], 0, 'f', 3));
    }

    QStringList extra;
    extra << tr("F %1 mm/min").arg(s.feed, 0, 'f', 0);
    extra << tr("S %1").arg(s.spindle, 0, 'f', 0);
    if (!s.pins.isEmpty())
        extra << tr("Pins: %1").arg(s.pins);
    if (!s.accessories.isEmpty())
        extra << tr("On: %1").arg(s.accessories);
    m_details->setText(connected ? extra.join(QStringLiteral("   ")) : QString());
}

void DroWidget::updateEnabled()
{
    const bool on = m_ctl->isReady() && m_ctl->jobState() == GrblController::JobState::Idle;
    for (const Row &r : std::as_const(m_rows)) {
        r.zero->setEnabled(on);
        r.gotoZero->setEnabled(on);
    }
    m_zeroAll->setEnabled(on);
    m_gotoXY->setEnabled(on);
}

bool DroWidget::eventFilter(QObject *obj, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonDblClick) {
        const QVariant row = obj->property("droRow");
        if (row.isValid()) {
            editPosition(row.toInt());
            return true;
        }
    }
    return QWidget::eventFilter(obj, event);
}

void DroWidget::editPosition(int row)
{
    if (!m_ctl->isReady() || m_ctl->jobState() != GrblController::JobState::Idle || row >= m_rows.size())
        return;
    const QChar axis = m_rows.at(row).axis;
    bool ok = false;
    const double v = QInputDialog::getDouble(this, tr("Set %1 position").arg(axis),
                                             tr("New work position for %1 (mm):").arg(axis),
                                             m_ctl->status().wpos[row], -100000, 100000, 3, &ok);
    if (ok)
        m_ctl->setWorkPosition(axis, v);
}
