#include "wizarddialogs.h"

#include "grblcontroller.h"
#include "jobrunner.h"
#include "probedialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTableWidget>
#include <QTime>
#include <QVBoxLayout>

#include <cmath>

namespace {

QDoubleSpinBox *spin(QWidget *parent, double min, double max, double value, const QString &suffix, int decimals = 2)
{
    auto *s = new QDoubleSpinBox(parent);
    s->setRange(min, max);
    s->setDecimals(decimals);
    s->setValue(value);
    s->setSuffix(suffix);
    return s;
}

QString hms(qint64 ms)
{
    return QTime::fromMSecsSinceStartOfDay(int(ms % (24 * 3600 * 1000))).toString(QStringLiteral("HH:mm:ss"));
}

} // namespace

// ---------------------------------------------------------------------------
// Surfacing

SurfacingDialog::SurfacingDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Surfacing"));
    QSettings s;
    s.beginGroup(QStringLiteral("surfacing"));
    const Surfacing::Params d;
    m_dia = spin(this, 0.5, 100, s.value(QStringLiteral("dia"), d.toolDiameter).toDouble(), QStringLiteral(" mm"));
    m_stepover = spin(this, 5, 95, s.value(QStringLiteral("stepover"), d.stepoverPct).toDouble(), QStringLiteral(" %"), 0);
    m_feed = spin(this, 10, 20000, s.value(QStringLiteral("feed"), d.feed).toDouble(), QStringLiteral(" mm/min"), 0);
    m_rpm = spin(this, 0, 60000, s.value(QStringLiteral("rpm"), d.rpm).toDouble(), QStringLiteral(" RPM"), 0);
    m_width = spin(this, 1, 5000, s.value(QStringLiteral("width"), d.width).toDouble(), QStringLiteral(" mm"), 1);
    m_length = spin(this, 1, 5000, s.value(QStringLiteral("length"), d.length).toDouble(), QStringLiteral(" mm"), 1);
    m_depth = spin(this, 0.01, 50, s.value(QStringLiteral("depth"), d.depthPerPass).toDouble(), QStringLiteral(" mm"));
    m_final = spin(this, 0.01, 200, s.value(QStringLiteral("final"), d.finalDepth).toDouble(), QStringLiteral(" mm"));
    m_safe = spin(this, 1, 200, s.value(QStringLiteral("safeZ"), d.safeZ).toDouble(), QStringLiteral(" mm"), 1);
    m_dir = new QComboBox(this);
    m_dir->addItem(tr("Along X"));
    m_dir->addItem(tr("Along Y"));
    m_dir->setCurrentIndex(s.value(QStringLiteral("alongX"), true).toBool() ? 0 : 1);
    m_coolant = new QCheckBox(tr("Coolant on (M8)"), this);
    m_coolant->setChecked(s.value(QStringLiteral("coolant"), d.coolant).toBool());
    m_framing = new QCheckBox(tr("Framing pass along the edges"), this);
    m_framing->setChecked(s.value(QStringLiteral("framing"), d.framing).toBool());

    auto *intro = new QLabel(tr("Flattens an area starting at work zero (X0 Y0 is the front-left corner, Z0 the top "
                                "of the surface). The job is loaded like a file so you can check it before running."),
                             this);
    intro->setWordWrap(true);
    m_summary = new QLabel(this);
    m_summary->setWordWrap(true);

    auto *form = new QFormLayout;
    form->addRow(tr("Bit diameter:"), m_dia);
    form->addRow(tr("Stepover:"), m_stepover);
    form->addRow(tr("Feed rate:"), m_feed);
    form->addRow(tr("Spindle speed:"), m_rpm);
    form->addRow(tr("Width (X):"), m_width);
    form->addRow(tr("Length (Y):"), m_length);
    form->addRow(tr("Depth per pass:"), m_depth);
    form->addRow(tr("Final depth:"), m_final);
    form->addRow(tr("Safe height:"), m_safe);
    form->addRow(tr("Direction:"), m_dir);
    form->addRow(QString(), m_coolant);
    form->addRow(QString(), m_framing);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Create job"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *lay = new QVBoxLayout(this);
    lay->addWidget(intro);
    lay->addLayout(form);
    lay->addWidget(m_summary);
    lay->addWidget(buttons);

    for (QDoubleSpinBox *sp : {m_dia, m_stepover, m_feed, m_width, m_length, m_depth, m_final})
        connect(sp, &QDoubleSpinBox::valueChanged, this, &SurfacingDialog::updateSummary);
    connect(m_dir, &QComboBox::currentIndexChanged, this, &SurfacingDialog::updateSummary);
    connect(m_framing, &QCheckBox::toggled, this, &SurfacingDialog::updateSummary);
    updateSummary();
}

Surfacing::Params SurfacingDialog::params() const
{
    Surfacing::Params p;
    p.toolDiameter = m_dia->value();
    p.stepoverPct = m_stepover->value();
    p.feed = m_feed->value();
    p.rpm = m_rpm->value();
    p.width = m_width->value();
    p.length = m_length->value();
    p.depthPerPass = m_depth->value();
    p.finalDepth = m_final->value();
    p.safeZ = m_safe->value();
    p.alongX = m_dir->currentIndex() == 0;
    p.coolant = m_coolant->isChecked();
    p.framing = m_framing->isChecked();
    return p;
}

void SurfacingDialog::updateSummary()
{
    const Surfacing::Params p = params();
    const int passes = int(std::ceil(p.finalDepth / p.depthPerPass - 1e-9));
    const double across = (p.alongX ? p.length : p.width) - p.toolDiameter;
    const int rows = across <= 0 ? 1 : int(std::ceil(across / (p.toolDiameter * p.stepoverPct / 100) - 1e-9)) + 1;
    const double along = std::max(0.0, (p.alongX ? p.width : p.length) - p.toolDiameter);
    const double cut = passes * (rows * along + across);
    m_summary->setText(tr("%n depth pass(es) of %1 rows, about %2 min of cutting.", nullptr, passes)
                           .arg(rows)
                           .arg(std::max(1.0, std::round(cut / p.feed))));
}

void SurfacingDialog::accept()
{
    const Surfacing::Params p = params();
    if (p.toolDiameter >= p.width || p.toolDiameter >= p.length) {
        QMessageBox::warning(this, windowTitle(), tr("The area must be larger than the bit."));
        return;
    }
    QSettings s;
    s.beginGroup(QStringLiteral("surfacing"));
    s.setValue(QStringLiteral("dia"), p.toolDiameter);
    s.setValue(QStringLiteral("stepover"), p.stepoverPct);
    s.setValue(QStringLiteral("feed"), p.feed);
    s.setValue(QStringLiteral("rpm"), p.rpm);
    s.setValue(QStringLiteral("width"), p.width);
    s.setValue(QStringLiteral("length"), p.length);
    s.setValue(QStringLiteral("depth"), p.depthPerPass);
    s.setValue(QStringLiteral("final"), p.finalDepth);
    s.setValue(QStringLiteral("safeZ"), p.safeZ);
    s.setValue(QStringLiteral("alongX"), p.alongX);
    s.setValue(QStringLiteral("coolant"), p.coolant);
    s.setValue(QStringLiteral("framing"), p.framing);
    QDialog::accept();
}

// ---------------------------------------------------------------------------
// Start from line

StartFromLineDialog::StartFromLineDialog(const GCodeJob &job, int suggestedSourceLine, QWidget *parent)
    : QDialog(parent)
    , m_job(job)
{
    setWindowTitle(tr("Start From Line"));
    resize(560, 560);

    m_line = new QSpinBox(this);
    m_line->setRange(1, std::max(1, job.sourceLineCount));
    m_line->setValue(std::clamp(suggestedSourceLine + 1, 1, std::max(1, job.sourceLineCount)));
    m_safeZ = spin(this, -1000, 1000, 10, QString(), 3);
    m_delay = spin(this, 0, 60, QSettings().value(QStringLiteral("toolchange/spindleDelay"), 4).toDouble(), tr(" s"), 1);
    m_info = new QLabel(this);
    m_info->setWordWrap(true);
    m_info->setTextFormat(Qt::RichText);
    m_preview = new QPlainTextEdit(this);
    m_preview->setReadOnly(true);
    m_preview->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));

    auto *warn = new QLabel(tr("The machine first rises to the safe height, moves to where that line starts, restores "
                               "the spindle, coolant and feed the file had set by then, and plunges back down. "
                               "Check the preview, and that the work zero has not changed."),
                            this);
    warn->setWordWrap(true);

    auto *form = new QFormLayout;
    form->addRow(tr("Start at file line:"), m_line);
    form->addRow(tr("Safe height (work Z):"), m_safeZ);
    form->addRow(tr("Spindle spin-up wait:"), m_delay);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_start = buttons->addButton(tr("Start"), QDialogButtonBox::AcceptRole);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *lay = new QVBoxLayout(this);
    lay->addWidget(warn);
    lay->addLayout(form);
    lay->addWidget(m_info);
    lay->addWidget(new QLabel(tr("Sent before that line:"), this));
    lay->addWidget(m_preview, 1);
    lay->addWidget(buttons);

    connect(m_line, &QSpinBox::valueChanged, this, &StartFromLineDialog::update);
    connect(m_safeZ, &QDoubleSpinBox::valueChanged, this, [this] {
        m_safeZTouched = true;
        update();
    });
    connect(m_delay, &QDoubleSpinBox::valueChanged, this, &StartFromLineDialog::update);
    update();
}

void StartFromLineDialog::update()
{
    // First job line at or after the chosen source line.
    const int src = m_line->value() - 1;
    m_index = int(m_job.lines.size());
    for (int i = 0; i < m_job.lines.size(); ++i) {
        if (m_job.lines.at(i).sourceLine >= src) {
            m_index = i;
            break;
        }
    }
    if (m_index == 0) {
        m_preamble.clear();
        m_info->setText(tr("That is the start of the file: the same as Run job."));
        m_preview->clear();
        m_start->setEnabled(!m_job.lines.isEmpty());
        return;
    }
    const ModalState st = scanModalState(m_job, m_index);
    if (!m_safeZTouched) {
        const QSignalBlocker b(m_safeZ);
        m_safeZ->setValue(st.maxZKnown ? st.maxZ : (st.inches() ? 0.5 : 10));
    }
    m_safeZ->setSuffix(st.inches() ? QStringLiteral(" in") : QStringLiteral(" mm"));
    m_preamble = resumeFromLinePreamble(st, m_safeZ->value(), m_delay->value());

    QString info;
    if (m_index >= m_job.lines.size()) {
        info = tr("<b>Nothing left to send after that line.</b>");
    } else {
        const GCodeJob::Line &l = m_job.lines.at(m_index);
        info = tr("Starts at line %1: <code>%2</code><br>").arg(l.sourceLine + 1).arg(QString::fromLatin1(l.text).toHtmlEscaped());
        info += tr("Tool in use there: %1 &middot; spindle %2 &middot; %3 lines left")
                    .arg(st.tool > 0 ? QStringLiteral("T%1").arg(st.tool) : tr("not set"))
                    .arg(st.spindleOn() ? QStringLiteral("%1 S%2").arg(st.spindle).arg(st.speed) : tr("off"))
                    .arg(m_job.lines.size() - m_index);
        if (!st.posKnown[0] || !st.posKnown[1])
            info += tr("<br><b>The XY position at that line is not known</b> (no absolute move before it) - the machine will not move in XY first.");
        if (st.maxZKnown && m_safeZ->value() < st.maxZ)
            info += tr("<br><b>The safe height is below the highest Z used so far (%1).</b>").arg(st.maxZ);
        if (st.offsetsChanged)
            info += tr("<br><b>The file changes work offsets (G10/G92) before this line.</b> They are not replayed; "
                       "check the work zero is what this part of the file expects.");
        if (continuesModalArc(st, l.text)) {
            info += tr("<br><b>This line continues an arc (G2/G3) from the line before.</b> Choose a line that "
                       "starts a move.");
            m_info->setText(info);
            m_preview->setPlainText(m_preamble.join(QLatin1Char('\n')));
            m_start->setEnabled(false);
            return;
        }
    }
    m_info->setText(info);
    m_preview->setPlainText(m_preamble.join(QLatin1Char('\n')));
    m_start->setEnabled(m_index < m_job.lines.size());
}

// ---------------------------------------------------------------------------
// Tool change

ToolChangeDialog::ToolChangeDialog(GrblController *ctl, JobRunner *runner, int tool, const QString &description, int sourceLine,
                                   QWidget *parent)
    : QDialog(parent, Qt::Tool)
    , m_ctl(ctl)
    , m_runner(runner)
{
    setWindowTitle(tr("Tool Change"));
    setProperty("qtcnc_jogKeys", true);
    setAttribute(Qt::WA_DeleteOnClose);

    auto *title = new QLabel(this);
    QString t = tool >= 0 ? tr("<h3>Change to tool T%1</h3>").arg(tool) : tr("<h3>Tool change</h3>");
    if (!description.isEmpty())
        t += QStringLiteral("<p>%1</p>").arg(description.toHtmlEscaped());
    t += tr("<p>The job stopped at line %1 and the spindle has been switched off.</p>"
            "<ol><li>Jog clear and change the tool.</li>"
            "<li>Set Z zero for the new tool, e.g. with the touch plate below.</li>"
            "<li>Remove the probe, then Continue: the machine returns to where it stopped, restarts the spindle "
            "and carries on.</li></ol>")
             .arg(sourceLine + 1);
    title->setText(t);
    title->setWordWrap(true);
    title->setMinimumWidth(440);

    m_state = new QLabel(this);
    m_state->setWordWrap(true);
    m_probe = new QPushButton(tr("Probe Z with touch plate"), this);
    m_probe->setToolTip(tr("Runs the Z probe configured in the Probe wizard"));
    m_continue = new QPushButton(tr("Continue job"), this);
    m_continue->setDefault(true);
    m_stop = new QPushButton(tr("Stop job"), this);

    connect(m_probe, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, windowTitle(), tr("Is the touch plate under the bit and the clip attached?")) != QMessageBox::Yes)
            return;
        m_probing = m_runner->runProgram(tr("Probe Z (tool change)"), ProbeDialog::savedZProbeProgram());
        updateState();
    });
    connect(m_continue, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, windowTitle(), tr("Probe removed and the new tool fitted? The spindle will restart.")) != QMessageBox::Yes)
            return;
        m_runner->continueAfterToolChange();
        updateState();
    });
    connect(m_stop, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, windowTitle(), tr("Stop the job here?")) == QMessageBox::Yes)
            m_runner->abortToolChange();
    });

    auto *buttons = new QHBoxLayout;
    buttons->addWidget(m_probe);
    buttons->addStretch();
    buttons->addWidget(m_stop);
    buttons->addWidget(m_continue);
    auto *lay = new QVBoxLayout(this);
    lay->addWidget(title);
    lay->addWidget(m_state);
    lay->addLayout(buttons);

    connect(m_ctl, &GrblController::statusChanged, this, &ToolChangeDialog::updateState);
    connect(m_runner, &JobRunner::toolChangeReady, this, &ToolChangeDialog::updateState);
    connect(m_runner, &JobRunner::programFinished, this, [this](const QString &, bool ok, const QString &reason) {
        if (!m_probing)
            return;
        m_probing = false;
        m_state->setText(ok ? tr("Z probed. Remove the plate and clip before continuing.")
                            : tr("Probing failed: %1").arg(reason));
        updateState();
    });
    // Close once the job has moved on (continued or stopped).
    connect(m_runner, &JobRunner::sectionStarted, this, &QDialog::close);
    connect(m_runner, &JobRunner::fileFinished, this, &QDialog::close);
    updateState();
    adjustSize();
}

void ToolChangeDialog::updateState()
{
    const bool idle = m_ctl->isReady() && m_ctl->status().state == QLatin1String("Idle")
        && m_ctl->jobState() == GrblController::JobState::Idle;
    m_probe->setEnabled(idle && !m_probing && m_runner->canContinueToolChange());
    m_continue->setEnabled(idle && !m_probing && m_runner->canContinueToolChange());
    if (m_probing)
        m_state->setText(tr("Probing..."));
    else if (!m_runner->canContinueToolChange() && m_runner->inToolChange())
        m_state->setText(tr("Reading the machine state..."));
    else if (m_ctl->isAlarm())
        m_state->setText(tr("The machine is in alarm - unlock it before continuing."));
    else if (m_state->text() == tr("Reading the machine state...") || m_state->text().startsWith(tr("The machine is in alarm")))
        m_state->clear();
}

// ---------------------------------------------------------------------------
// Job history

namespace JobHistory {

namespace {
const QString kKey = QStringLiteral("history/jobs");
}

QVector<Entry> load()
{
    QVector<Entry> out;
    const QJsonArray arr = QJsonDocument::fromJson(QSettings().value(kKey).toByteArray()).array();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        Entry e;
        e.file = o.value(QStringLiteral("file")).toString();
        e.start = QDateTime::fromString(o.value(QStringLiteral("start")).toString(), Qt::ISODate);
        e.end = QDateTime::fromString(o.value(QStringLiteral("end")).toString(), Qt::ISODate);
        e.completed = o.value(QStringLiteral("completed")).toBool();
        e.result = o.value(QStringLiteral("result")).toString();
        e.runMs = qint64(o.value(QStringLiteral("runMs")).toDouble());
        out.append(e);
    }
    return out;
}

void record(const Entry &e)
{
    QJsonArray arr = QJsonDocument::fromJson(QSettings().value(kKey).toByteArray()).array();
    QJsonObject o;
    o.insert(QStringLiteral("file"), e.file);
    o.insert(QStringLiteral("start"), e.start.toString(Qt::ISODate));
    o.insert(QStringLiteral("end"), e.end.toString(Qt::ISODate));
    o.insert(QStringLiteral("completed"), e.completed);
    o.insert(QStringLiteral("result"), e.result);
    o.insert(QStringLiteral("runMs"), double(e.runMs));
    arr.prepend(o);
    while (arr.size() > 50)
        arr.removeLast();
    QSettings().setValue(kKey, QJsonDocument(arr).toJson(QJsonDocument::Compact));
}

void clear()
{
    QSettings().remove(kKey);
}

} // namespace JobHistory

JobHistoryDialog::JobHistoryDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Job History"));
    resize(760, 420);
    const QVector<JobHistory::Entry> jobs = JobHistory::load();
    auto *table = new QTableWidget(int(jobs.size()), 5, this);
    table->setHorizontalHeaderLabels({QString(), tr("Started"), tr("File"), tr("Run time"), tr("Result")});
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    for (int i = 0; i < jobs.size(); ++i) {
        const JobHistory::Entry &e = jobs.at(i);
        auto *ok = new QTableWidgetItem(e.completed ? QStringLiteral("✔") : QStringLiteral("✖"));
        ok->setForeground(e.completed ? QColor(22, 163, 74) : QColor(220, 38, 38));
        table->setItem(i, 0, ok);
        table->setItem(i, 1, new QTableWidgetItem(QLocale().toString(e.start, QLocale::ShortFormat)));
        table->setItem(i, 2, new QTableWidgetItem(e.file));
        table->setItem(i, 3, new QTableWidgetItem(hms(e.runMs)));
        table->setItem(i, 4, new QTableWidgetItem(e.result));
    }
    table->resizeColumnsToContents();
    table->setColumnWidth(2, std::min(table->columnWidth(2), 260));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    QPushButton *clearBtn = buttons->addButton(tr("Clear history"), QDialogButtonBox::ResetRole);
    connect(clearBtn, &QPushButton::clicked, this, [this, table] {
        if (QMessageBox::question(this, windowTitle(), tr("Clear the job history?")) == QMessageBox::Yes) {
            JobHistory::clear();
            table->setRowCount(0);
        }
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *lay = new QVBoxLayout(this);
    if (jobs.isEmpty())
        lay->addWidget(new QLabel(tr("No jobs have been run yet."), this));
    lay->addWidget(table, 1);
    lay->addWidget(buttons);
}
