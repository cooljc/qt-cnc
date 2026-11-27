#include "probedialog.h"

#include "grblcontroller.h"
#include "jobrunner.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

const char *kAutoName = "Probe (auto)";

QDoubleSpinBox *spin(QWidget *parent, double min, double max, double value, const QString &suffix, int decimals = 2)
{
    auto *s = new QDoubleSpinBox(parent);
    s->setRange(min, max);
    s->setDecimals(decimals);
    s->setValue(value);
    s->setSuffix(suffix);
    return s;
}

} // namespace

ProbeDialog::ProbeDialog(GrblController *ctl, JobRunner *runner, QWidget *parent)
    : QDialog(parent, Qt::Tool)
    , m_ctl(ctl)
    , m_runner(runner)
{
    setWindowTitle(tr("Probe"));
    setProperty("qtcnc_jogKeys", true); // jog keys keep working while this is active
    setAttribute(Qt::WA_DeleteOnClose);
    QSettings s;

    m_type = new QComboBox(this);
    m_type->addItem(tr("OpenBuilds XYZ Probe Plus"), XyzProbePlus);
    m_type->addItem(tr("Z touch plate"), ZPlate);
    m_type->addItem(tr("Custom XYZ probe"), Custom);
    m_type->setCurrentIndex(std::max(0, m_type->findData(s.value(QStringLiteral("probe/type"), XyzProbePlus).toInt())));

    m_op = new QComboBox(this);
    m_thickness = spin(this, 0, 100, s.value(QStringLiteral("probe/plateThickness"), 20).toDouble(), QStringLiteral(" mm"));
    m_cx = spin(this, -50, 50, s.value(QStringLiteral("probe/customX"), 6).toDouble(), QStringLiteral(" mm"));
    m_cy = spin(this, -50, 50, s.value(QStringLiteral("probe/customY"), 6).toDouble(), QStringLiteral(" mm"));
    m_cz = spin(this, 0, 100, s.value(QStringLiteral("probe/customZ"), 8).toDouble(), QStringLiteral(" mm"));
    m_bit = spin(this, 0, 100, s.value(QStringLiteral("probe/bit"), 6.35).toDouble(), QString(), 3);
    m_bitUnit = new QComboBox(this);
    m_bitUnit->addItem(QStringLiteral("mm"));
    m_bitUnit->addItem(QStringLiteral("inch"));
    m_bitUnit->setCurrentIndex(s.value(QStringLiteral("probe/bitInch"), false).toBool() ? 1 : 0);
    auto *bitRow = new QWidget(this);
    auto *bl = new QHBoxLayout(bitRow);
    bl->setContentsMargins(0, 0, 0, 0);
    bl->addWidget(m_bit, 1);
    bl->addWidget(m_bitUnit);

    m_corner = new QComboBox(this);
    m_corner->addItem(tr("Front left"), int(ProbePrograms::Corner::FrontLeft));
    m_corner->addItem(tr("Front right"), int(ProbePrograms::Corner::FrontRight));
    m_corner->addItem(tr("Rear left"), int(ProbePrograms::Corner::RearLeft));
    m_corner->addItem(tr("Rear right"), int(ProbePrograms::Corner::RearRight));
    m_corner->addItem(tr("Centre"), int(ProbePrograms::Corner::Centre));
    m_corner->setCurrentIndex(s.value(QStringLiteral("probe/corner"), 0).toInt());
    m_stockW = spin(this, 1, 5000, s.value(QStringLiteral("probe/stockW"), 200).toDouble(), QStringLiteral(" mm"), 1);
    m_stockL = spin(this, 1, 5000, s.value(QStringLiteral("probe/stockL"), 200).toDouble(), QStringLiteral(" mm"), 1);

    m_form = new QFormLayout;
    m_form->addRow(tr("Probe:"), m_type);
    m_form->addRow(tr("Operation:"), m_op);
    m_form->addRow(tr("Plate thickness:"), m_thickness);
    m_form->addRow(tr("X offset:"), m_cx);
    m_form->addRow(tr("Y offset:"), m_cy);
    m_form->addRow(tr("Z offset:"), m_cz);
    m_form->addRow(tr("Bit diameter:"), bitRow);
    m_form->addRow(tr("Work zero at:"), m_corner);
    m_form->addRow(tr("Stock width (X):"), m_stockW);
    m_form->addRow(tr("Stock length (Y):"), m_stockL);

    m_instructions = new QLabel(this);
    m_instructions->setWordWrap(true);
    m_instructions->setMinimumHeight(60);
    m_test = new QLabel(this);
    m_test->setWordWrap(true);
    m_skipTest = new QCheckBox(tr("Skip the probe input test"), this);

    m_showCode = new QToolButton(this);
    m_showCode->setText(tr("Show G-code"));
    m_showCode->setCheckable(true);
    m_code = new QPlainTextEdit(this);
    m_code->setReadOnly(true);
    m_code->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_code->setVisible(false);
    connect(m_showCode, &QToolButton::toggled, m_code, &QWidget::setVisible);

    m_result = new QLabel(this);
    m_result->setWordWrap(true);
    m_result->setTextInteractionFlags(Qt::TextSelectableByMouse);

    m_run = new QPushButton(tr("Run probe"), this);
    m_run->setDefault(true);
    connect(m_run, &QPushButton::clicked, this, &ProbeDialog::run);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    buttons->addButton(m_run, QDialogButtonBox::ActionRole);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *lay = new QVBoxLayout(this);
    lay->addLayout(m_form);
    lay->addWidget(m_instructions);
    lay->addWidget(m_test);
    lay->addWidget(m_skipTest);
    lay->addWidget(m_showCode, 0, Qt::AlignLeft);
    lay->addWidget(m_code, 1);
    lay->addWidget(m_result);
    lay->addWidget(buttons);

    connect(m_type, &QComboBox::currentIndexChanged, this, &ProbeDialog::updateUi);
    for (QComboBox *c : {m_op, m_bitUnit, m_corner})
        connect(c, &QComboBox::currentIndexChanged, this, &ProbeDialog::updateUi);
    for (QDoubleSpinBox *sp : {m_thickness, m_cx, m_cy, m_cz, m_bit, m_stockW, m_stockL})
        connect(sp, &QDoubleSpinBox::valueChanged, this, &ProbeDialog::updateUi);
    connect(m_skipTest, &QCheckBox::toggled, this, &ProbeDialog::onStatus);
    connect(m_ctl, &GrblController::statusChanged, this, &ProbeDialog::onStatus);
    connect(m_ctl, &GrblController::jobStateChanged, this, &ProbeDialog::onStatus);
    connect(m_ctl, &GrblController::probeResult, this, [this](double x, double y, double z, bool ok) {
        m_lastProbe[0] = x;
        m_lastProbe[1] = y;
        m_lastProbe[2] = z;
        m_lastProbeOk = ok;
    });
    connect(m_runner, &JobRunner::programFinished, this, &ProbeDialog::onProgramFinished);

    updateUi();
    resize(460, sizeHint().height());
}

ProbePrograms::Probe ProbeDialog::probe() const
{
    ProbePrograms::Probe p;
    switch (m_type->currentData().toInt()) {
    case XyzProbePlus:
        p = {10, 10, 9};
        break;
    case ZPlate:
        p = {0, 0, m_thickness->value()};
        break;
    default:
        p = {m_cx->value(), m_cy->value(), m_cz->value()};
        break;
    }
    return p;
}

QStringList ProbeDialog::savedZProbeProgram()
{
    QSettings s;
    const int type = s.value(QStringLiteral("probe/type"), XyzProbePlus).toInt();
    double z = 9;
    if (type == ZPlate)
        z = s.value(QStringLiteral("probe/plateThickness"), 20).toDouble();
    else if (type == Custom)
        z = s.value(QStringLiteral("probe/customZ"), 8).toDouble();
    return ProbePrograms::zPlate(z);
}

void ProbeDialog::updateUi()
{
    const int type = m_type->currentData().toInt();
    // Operations offered for this probe.
    const int prevOp = m_op->currentData().isValid() ? m_op->currentData().toInt()
                                                     : QSettings().value(QStringLiteral("probe/op"), OpAuto).toInt();
    {
        const QSignalBlocker b(m_op);
        m_op->clear();
        if (type == XyzProbePlus)
            m_op->addItem(tr("Auto XYZ (finds the hole centre, any bit)"), OpAuto);
        if (type != ZPlate) {
            m_op->addItem(tr("XYZ corner"), OpXYZ);
            m_op->addItem(tr("X only"), OpX);
            m_op->addItem(tr("Y only"), OpY);
        }
        m_op->addItem(tr("Z only"), OpZ);
        m_op->setCurrentIndex(std::max(0, m_op->findData(prevOp)));
    }
    const int op = m_op->currentData().toInt();

    m_form->setRowVisible(m_thickness, type == ZPlate);
    for (QWidget *w : {static_cast<QWidget *>(m_cx), static_cast<QWidget *>(m_cy), static_cast<QWidget *>(m_cz)})
        m_form->setRowVisible(w, type == Custom);
    m_form->setRowVisible(m_bit->parentWidget(), op == OpXYZ || op == OpX || op == OpY);
    m_form->setRowVisible(m_corner, op == OpXYZ);
    const bool stock = op == OpXYZ && m_corner->currentIndex() != 0;
    m_form->setRowVisible(m_stockW, stock);
    m_form->setRowVisible(m_stockL, stock);

    QString text;
    switch (op) {
    case OpAuto:
        text = tr("Place the probe on the front-left corner of the stock. Position the bit above the hole in the plate, "
                  "just above the plate, and clip the magnet to the collet. The probe finds the plate, then the centre of "
                  "the hole, so the bit diameter does not matter.");
        break;
    case OpXYZ:
        text = tr("Place the probe on the front-left corner of the stock. Position the bit above the hole in the plate, "
                  "just above the plate, and clip the magnet to the collet.");
        break;
    case OpX:
        text = tr("Position the bit to the left of the probe plate (within 25 mm), below its top surface, and clip the magnet to the collet.");
        break;
    case OpY:
        text = tr("Position the bit in front of the probe plate (within 25 mm), below its top surface, and clip the magnet to the collet.");
        break;
    default:
        text = tr("Position the bit above the probe plate (within 25 mm) and clip the magnet to the collet or the alligator clip to the bit.");
        break;
    }
    m_instructions->setText(text);
    m_code->setPlainText(op == OpAuto ? ProbePrograms::autoStart(probe()).join(QLatin1Char('\n')) + tr("\n(then six moves to find the hole centre)")
                                      : currentProgram().join(QLatin1Char('\n')));
    save();
    onStatus();
}

QStringList ProbeDialog::currentProgram() const
{
    ProbePrograms::Params p;
    p.probe = probe();
    const int op = m_op->currentData().toInt();
    p.mode = op == OpX ? ProbePrograms::Mode::X
        : op == OpY    ? ProbePrograms::Mode::Y
        : op == OpZ    ? ProbePrograms::Mode::Z
                       : ProbePrograms::Mode::XYZ;
    p.bitDiameter = m_bit->value() * (m_bitUnit->currentIndex() == 1 ? 25.4 : 1);
    p.corner = ProbePrograms::Corner(m_corner->currentData().toInt());
    p.stockWidth = m_stockW->value();
    p.stockLength = m_stockL->value();
    return ProbePrograms::program(p);
}

void ProbeDialog::save()
{
    QSettings s;
    s.setValue(QStringLiteral("probe/type"), m_type->currentData().toInt());
    if (m_op->currentData().isValid())
        s.setValue(QStringLiteral("probe/op"), m_op->currentData().toInt());
    s.setValue(QStringLiteral("probe/plateThickness"), m_thickness->value());
    s.setValue(QStringLiteral("probe/customX"), m_cx->value());
    s.setValue(QStringLiteral("probe/customY"), m_cy->value());
    s.setValue(QStringLiteral("probe/customZ"), m_cz->value());
    s.setValue(QStringLiteral("probe/bit"), m_bit->value());
    s.setValue(QStringLiteral("probe/bitInch"), m_bitUnit->currentIndex() == 1);
    s.setValue(QStringLiteral("probe/corner"), m_corner->currentIndex());
    s.setValue(QStringLiteral("probe/stockW"), m_stockW->value());
    s.setValue(QStringLiteral("probe/stockL"), m_stockL->value());
}

void ProbeDialog::onStatus()
{
    const QString pins = m_ctl->status().pins;
    if (pins.contains(QLatin1Char('P')))
        m_probeTouched = true;
    if (m_running) {
        m_test->setText(tr("Probing..."));
    } else if (m_probeTouched) {
        m_test->setText(tr("<span style='color:#16a34a'>&#10003; Probe input works.</span>"));
    } else {
        m_test->setText(tr("Test the probe: touch the clip to the plate. This confirms the probe input works before moving."));
    }
    const bool ready = m_ctl->isReady() && m_ctl->status().state == QLatin1String("Idle")
        && m_ctl->jobState() == GrblController::JobState::Idle && !m_runner->programActive();
    m_run->setEnabled(!m_running && ready && (m_probeTouched || m_skipTest->isChecked()));
    if (!m_ctl->isReady())
        m_run->setToolTip(tr("Not connected"));
    else if (!ready)
        m_run->setToolTip(tr("The machine must be Idle"));
    else
        m_run->setToolTip(QString());
}

void ProbeDialog::run()
{
    m_result->clear();
    m_auto = m_op->currentData().toInt() == OpAuto;
    QStringList lines;
    QString name;
    if (m_auto) {
        m_autoState = ProbePrograms::AutoState{};
        m_autoState.zOffset = probe().zOffset;
        lines = ProbePrograms::autoStart(probe());
        name = QString::fromLatin1(kAutoName);
    } else {
        lines = currentProgram();
        name = tr("Probe (%1)").arg(m_op->currentText());
    }
    m_lastProbeOk = false;
    if (!m_runner->runProgram(name, lines)) {
        m_result->setText(tr("Could not start probing (is the machine idle?)"));
        return;
    }
    m_running = true;
    onStatus();
}

void ProbeDialog::onProgramFinished(const QString &name, bool completed, const QString &reason)
{
    if (!m_running || !name.startsWith(QLatin1String("Probe")))
        return;
    if (!completed) {
        m_running = false;
        m_result->setText(tr("<b style='color:#dc2626'>Probing failed:</b> %1").arg(reason.toHtmlEscaped()));
        onStatus();
        return;
    }
    if (m_auto && !m_autoState.done) {
        if (!m_lastProbeOk) {
            m_running = false;
            m_result->setText(tr("<b style='color:#dc2626'>Probing failed:</b> no probe contact reported."));
            onStatus();
            return;
        }
        const QStringList next = ProbePrograms::autoNext(m_autoState, m_lastProbe[0], m_lastProbe[1]);
        if (!next.isEmpty()) {
            m_lastProbeOk = false;
            if (!m_runner->runProgram(QString::fromLatin1(kAutoName), next)) {
                m_running = false;
                m_result->setText(tr("Could not continue probing."));
                onStatus();
            }
            return;
        }
    }
    m_running = false;
    QString text = tr("<b style='color:#16a34a'>Probe complete.</b> Remove the probe clip and plate before continuing.");
    if (m_auto)
        text += QStringLiteral("<br>") + tr("Approximate bit diameter: %1 mm").arg(m_autoState.bitDiameter(), 0, 'f', 2);
    m_result->setText(text);
    m_probeTouched = false; // test again next time
    onStatus();
}
