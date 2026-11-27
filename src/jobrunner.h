#pragma once

#include "gcodejob.h"
#include "grblcontroller.h"
#include "jobplanner.h"

#include <QObject>
#include <QStringList>
#include <QVector>

// Runs G-code through the controller: whole files (split into sections at
// tool changes), and short programs such as macros or probe cycles.
//
// Tool changes (M6), with the Pause policy: the file is sent up to the M6,
// then once the machine has stopped the spindle and coolant are switched off
// and toolChangeRequired() is emitted. The machine is free to jog or probe
// (runProgram) meanwhile. continueAfterToolChange() returns to where the job
// stopped (via a safe height), restores spindle, coolant, feed and modal
// state, and sends the rest of the file.
class JobRunner : public QObject
{
    Q_OBJECT
public:
    enum class Kind { None, File, Program };
    Q_ENUM(Kind)

    enum class ToolChangePolicy {
        Pause,            // stop and ask the operator (default)
        SendToController, // leave M6 in (grblHAL tool change support)
        Ignore,           // strip M6 and carry on
    };
    Q_ENUM(ToolChangePolicy)

    struct Options
    {
        ToolChangePolicy toolChange = ToolChangePolicy::Pause;
        double spindleDelaySec = 4;     // wait after restarting the spindle
        bool pauseBeforeFirstMotion = false; // also stop for an M6 before any movement
    };

    explicit JobRunner(GrblController *ctl, QObject *parent = nullptr);

    void setOptions(const Options &o) { m_options = o; }
    const Options &options() const { return m_options; }

    // Runs job lines [startIndex, end) with optional preamble lines first.
    bool startFile(const GCodeJob &job, int startIndex = 0, const QStringList &preamble = {});
    // Runs a short program (macro, probe cycle...). Allowed during a tool change.
    bool runProgram(const QString &name, const QStringList &lines);

    Kind activeKind() const; // Program while a program runs, else File during a file run
    bool fileRunActive() const { return m_file.active; }
    bool programActive() const { return m_programActive; }
    bool inToolChange() const { return m_file.active && m_file.waitingForTool; }
    bool canContinueToolChange() const { return inToolChange() && m_file.modalCaptured; }
    int pendingTool() const { return m_file.pendingTool; }
    int pendingToolSourceLine() const;
    QString programName() const { return m_programName; }

    void continueAfterToolChange();
    // Ends a file run that is waiting at a tool change.
    void abortToolChange();

    // Whole-file progress (in job lines) and run time excluding tool changes.
    int fileLinesTotal() const { return m_file.endIndex - m_file.startIndex; }
    int fileLinesDone() const;
    qint64 fileElapsedMs() const;

signals:
    void fileStarted();
    void sectionStarted(int sectionIndex);
    void fileProgress(int done, int total, int sourceLine);
    void toolChangeRequired(int tool, int sourceLine);
    void toolChangeReady(); // modal state captured, Continue may be pressed
    void fileFinished(bool completed, const QString &reason, qint64 elapsedMs);
    void programFinished(const QString &name, bool completed, const QString &reason);

private:
    void onJobProgress(int acked, int total, int sourceLine);
    void onJobFinished(bool completed, const QString &reason, qint64 elapsedMs);
    bool startSection(int from, const QStringList &preamble, bool stripM6);
    void beginToolChange();
    void finishFile(bool completed, QString reason);
    void makeSafe();
    double unitScale() const; // positions are reported in inches with $13=1

    GrblController *m_ctl;
    Options m_options;

    struct FileRun
    {
        bool active = false;
        GCodeJob job;
        QVector<ToolChange> stops; // tool changes we pause at (jobIndex order)
        int startIndex = 0;
        int endIndex = 0;
        int sectionFrom = 0;   // first job line of the running section
        int sectionTo = 0;     // end (exclusive)
        int sectionPreamble = 0;
        int sectionIndex = 0;
        int nextStop = 0;      // index into stops
        qint64 elapsedBefore = 0;
        bool waitingForTool = false;
        bool modalCaptured = false;
        int pendingTool = -1;
        int rejectedLines = 0; // lines the controller rejected (operator chose Resume)
        ToolChangeResume resume;
        double stopWorkZ = 0;  // work Z (mm) where the job stopped, for the travel height
    } m_file;

    bool m_programActive = false;
    bool m_sectionRunning = false; // controller job belongs to the file run
    QString m_programName;
};
