#include "jobrunner.h"

#include <QTimer>

#include <algorithm>

JobRunner::JobRunner(GrblController *ctl, QObject *parent)
    : QObject(parent)
    , m_ctl(ctl)
{
    connect(m_ctl, &GrblController::jobProgress, this, &JobRunner::onJobProgress);
    connect(m_ctl, &GrblController::jobFinished, this, &JobRunner::onJobFinished);
    connect(m_ctl, &GrblController::connectionChanged, this, [this](GrblController::Connection c) {
        if (c == GrblController::Connection::Disconnected && m_file.active && m_file.waitingForTool)
            finishFile(false, tr("Disconnected during the tool change"));
    });
}

JobRunner::Kind JobRunner::activeKind() const
{
    if (m_programActive)
        return Kind::Program;
    if (m_file.active)
        return Kind::File;
    return Kind::None;
}

bool JobRunner::startFile(const GCodeJob &source, int startIndex, const QStringList &preamble)
{
    if (m_file.active || m_programActive || m_ctl->jobState() != GrblController::JobState::Idle)
        return false;
    startIndex = std::clamp(startIndex, 0, int(source.lines.size()));

    // Decide which M6 lines to stop at; strip the others (classic Grbl
    // rejects M6) unless the controller is meant to handle them.
    GCodeJob job = source;
    QVector<int> stopAt;
    if (m_options.toolChange != ToolChangePolicy::SendToController) {
        const QVector<ToolChange> all = findToolChanges(job);
        QVector<bool> drop(job.lines.size(), false);
        for (const ToolChange &tc : all) {
            // Don't stop for a tool that is never used (nothing moves after it).
            const bool stop = m_options.toolChange == ToolChangePolicy::Pause && tc.jobIndex >= startIndex
                && (!tc.beforeMotion || m_options.pauseBeforeFirstMotion) && hasMotionFrom(job, tc.jobIndex + 1);
            if (stop)
                continue;
            QByteArray &t = job.lines[tc.jobIndex].text;
            t = removeM6(t);
            drop[tc.jobIndex] = t.isEmpty();
        }
        GCodeJob kept;
        kept.fileName = job.fileName;
        kept.sourceLineCount = job.sourceLineCount;
        int newStart = 0;
        for (int i = 0; i < job.lines.size(); ++i) {
            if (i == startIndex)
                newStart = int(kept.lines.size());
            if (!drop.at(i))
                kept.lines.append(job.lines.at(i));
        }
        if (startIndex >= job.lines.size())
            newStart = int(kept.lines.size());
        job = kept;
        startIndex = newStart;
    }

    m_file = FileRun{};
    m_file.job = job;
    if (m_options.toolChange == ToolChangePolicy::Pause) {
        for (const ToolChange &tc : findToolChanges(job)) {
            if (tc.jobIndex >= startIndex)
                m_file.stops.append(tc);
        }
    }
    m_file.active = true;
    m_file.startIndex = startIndex;
    m_file.endIndex = int(job.lines.size());
    emit fileStarted();
    if (!startSection(startIndex, preamble, false)) {
        m_file = FileRun{};
        return false;
    }
    return true;
}

bool JobRunner::startSection(int from, const QStringList &preamble, bool stripM6)
{
    const int to = m_file.nextStop < m_file.stops.size() ? m_file.stops.at(m_file.nextStop).jobIndex : m_file.endIndex;
    GCodeJob slice = sliceJob(m_file.job, from, to, preamble, stripM6);
    int fileLines = to - from;
    if (stripM6 && from < to && removeM6(m_file.job.lines.at(from).text).isEmpty())
        --fileLines; // the M6 line itself is dropped
    if (fileLines <= 0)
        slice.lines.clear(); // nothing of the file to send: don't move back or restart the spindle for nothing
    slice.announce = false; // the file run as a whole is reported, not each section
    m_file.sectionFrom = from;
    m_file.sectionTo = to;
    m_file.sectionPreamble = int(slice.lines.size()) - (to - from);
    if (stripM6 && from < to && removeM6(m_file.job.lines.at(from).text).isEmpty())
        ++m_file.sectionPreamble; // the M6 line itself was dropped
    m_file.sectionPreamble = std::max(0, m_file.sectionPreamble);

    if (slice.lines.isEmpty()) {
        // Nothing to send before the next stop (e.g. an M6 right at the start).
        QTimer::singleShot(0, this, [this] {
            if (!m_file.active)
                return;
            if (m_file.sectionTo < m_file.endIndex)
                beginToolChange();
            else
                finishFile(true, tr("Completed"));
        });
        return true;
    }
    m_sectionRunning = true;
    if (!m_ctl->startJob(slice)) {
        m_sectionRunning = false;
        return false;
    }
    emit sectionStarted(m_file.sectionIndex++);
    return true;
}

bool JobRunner::runProgram(const QString &name, const QStringList &lines)
{
    if (m_programActive || m_sectionRunning || m_ctl->jobState() != GrblController::JobState::Idle)
        return false;
    if (m_file.active && m_file.waitingForTool && !m_file.modalCaptured)
        return false; // still recording the state and stopping the spindle
    GCodeJob job = prepareJob(lines, name);
    job.announce = false;
    m_programActive = true;
    m_programName = name;
    if (!m_ctl->startJob(job)) {
        m_programActive = false;
        return false;
    }
    return true;
}

void JobRunner::onJobProgress(int acked, int total, int sourceLine)
{
    Q_UNUSED(total)
    if (!m_sectionRunning)
        return;
    const int done = std::min(fileLinesTotal(),
                              m_file.sectionFrom - m_file.startIndex + std::max(0, acked - m_file.sectionPreamble));
    emit fileProgress(done, fileLinesTotal(), sourceLine);
}

void JobRunner::onJobFinished(bool completed, const QString &reason, qint64 elapsedMs)
{
    if (m_programActive) {
        m_programActive = false;
        emit programFinished(m_programName, completed, reason);
        return;
    }
    if (!m_sectionRunning)
        return;
    m_sectionRunning = false;
    m_file.elapsedBefore += elapsedMs;
    if (!completed && m_ctl->lastJobReachedEnd()) {
        // Every line went through but the operator resumed past rejected
        // ones: carry on with the next section, report it at the end.
        m_file.rejectedLines += m_ctl->lastJobErrors();
        completed = true;
    }
    if (!completed)
        finishFile(false, reason);
    else if (m_file.sectionTo < m_file.endIndex)
        beginToolChange();
    else
        finishFile(true, reason);
}

void JobRunner::beginToolChange()
{
    const ToolChange tc = m_file.stops.at(m_file.nextStop++);
    m_file.waitingForTool = true;
    m_file.modalCaptured = false;
    m_file.pendingTool = tc.tool;
    emit fileProgress(fileLinesDone(), fileLinesTotal(), m_file.job.lines.at(tc.jobIndex).sourceLine);
    emit toolChangeRequired(tc.tool, m_file.job.lines.at(tc.jobIndex).sourceLine);

    // Record where we are and the parser state, then make the spindle safe.
    m_ctl->query(QStringLiteral("$G"), this, [this](bool ok, int, const QStringList &lines) {
        if (!m_file.active || !m_file.waitingForTool)
            return;
        QString gc;
        for (const QString &l : lines) {
            if (l.startsWith(QLatin1String("[GC:")))
                gc = l.mid(4, l.size() - 5);
        }
        if (!ok || gc.isEmpty()) {
            finishFile(false, tr("Could not read the machine state at the tool change"));
            return;
        }
        const MachineStatus &s = m_ctl->status();
        const double k = unitScale();
        m_file.resume = ToolChangeResume{};
        m_file.resume.modal = parseModalReport(gc);
        for (int i = 0; i < kMaxAxes; ++i)
            m_file.resume.wpos[i] = s.wpos[i] * k;
        m_file.resume.safeMachineZ = s.mpos[2] * k;
        m_file.resume.axisCount = s.axisCount;
        m_file.stopWorkZ = s.wpos[2] * k;
        // Always (it costs nothing): the operator's hands go near the spindle.
        // query() is used because it is accepted whatever else is queued.
        makeSafe();
        m_file.modalCaptured = true;
        emit toolChangeReady();
    });
}

int JobRunner::pendingToolSourceLine() const
{
    if (!inToolChange() || m_file.nextStop == 0)
        return -1;
    return m_file.job.lines.at(m_file.stops.at(m_file.nextStop - 1).jobIndex).sourceLine;
}

void JobRunner::continueAfterToolChange()
{
    if (!canContinueToolChange() || m_ctl->jobState() != GrblController::JobState::Idle)
        return;
    ToolChangeResume r = m_file.resume;
    // Travel height (machine Z), the highest of: where the spindle was when the
    // job stopped, where the operator left it, and the job's height at the
    // stop measured with the new tool and Z zero (a longer tool needs more).
    const MachineStatus &s = m_ctl->status();
    const double k = unitScale();
    const double wcoZ = (s.mpos[2] - s.wpos[2]) * k;
    double travel = std::max({r.safeMachineZ, s.mpos[2] * k, m_file.stopWorkZ + wcoZ});
    // Stay inside soft limits (machine space is [-travel, 0], or [0, travel]
    // with "force origin" on an axis homing towards negative).
    if (m_ctl->setting(20, 0) != 0 && m_ctl->setting(132, 0) > 0) {
        const bool forceOrigin = m_ctl->firmware().options.contains(QLatin1Char('Z'))
            || (m_ctl->firmware().platform == QLatin1String("grblHAL") && (int(m_ctl->setting(22, 0)) & 0x08));
        const bool positive = forceOrigin && (int(m_ctl->setting(23, 0)) & 0x04);
        const double top = (positive ? m_ctl->setting(132, 0) : 0) - 0.5;
        travel = std::min(travel, std::max(top, s.mpos[2] * k));
    }
    r.safeMachineZ = travel;
    r.spindleDelaySec = m_options.spindleDelaySec;
    r.reportInches = unitScale() != 1;
    const int from = m_file.stops.at(m_file.nextStop - 1).jobIndex;
    m_file.waitingForTool = false;
    if (!startSection(from, toolChangeResumePreamble(r), true)) {
        // Keep waiting so the operator can try again (e.g. machine not idle).
        m_file.waitingForTool = true;
    }
}

void JobRunner::abortToolChange()
{
    if (inToolChange())
        finishFile(false, tr("Stopped at the tool change"));
}

int JobRunner::fileLinesDone() const
{
    if (!m_file.active)
        return 0;
    if (m_file.waitingForTool)
        return m_file.sectionTo - m_file.startIndex;
    return std::min(fileLinesTotal(), m_file.sectionFrom - m_file.startIndex
                                          + std::max(0, m_ctl->jobLinesAcked() - m_file.sectionPreamble));
}

qint64 JobRunner::fileElapsedMs() const
{
    return m_file.elapsedBefore + (m_sectionRunning ? m_ctl->jobElapsedMs() : 0);
}

double JobRunner::unitScale() const
{
    return m_ctl->setting(13, 0) != 0 ? 25.4 : 1.0;
}

void JobRunner::makeSafe()
{
    // Spindle and coolant off. Harmless if already off; refused (and
    // ignored) in alarm, where Grbl has stopped them anyway.
    if (m_ctl->isReady())
        m_ctl->query(QStringLiteral("M5 M9"), this, [this](bool, int, const QStringList &) {
            // Refresh the parser state shown to the operator.
            m_ctl->query(QStringLiteral("$G"), this, [](bool, int, const QStringList &) {});
        });
}

void JobRunner::finishFile(bool completed, QString reason)
{
    if (!m_file.active)
        return;
    const qint64 elapsed = m_file.elapsedBefore;
    if (completed && m_file.rejectedLines > 0) {
        completed = false;
        reason = tr("Finished, but %n line(s) were rejected by the controller", nullptr, m_file.rejectedLines);
    }
    const bool stoppedEarly = !completed && m_file.rejectedLines == 0;
    m_file = FileRun{};
    m_sectionRunning = false;
    if (stoppedEarly && m_ctl->jobState() == GrblController::JobState::Idle)
        makeSafe(); // e.g. stopped at a tool change, or the state couldn't be read
    emit fileFinished(completed, reason, elapsed);
}
