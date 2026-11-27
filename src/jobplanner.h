#pragma once

#include "gcodejob.h"
#include "statusreport.h"

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

#include <array>

// Helpers for running part of a job: modal state tracking, tool change (M6)
// detection, and the preambles that put the machine back into the right
// state before continuing. Pure functions; no I/O.

// G-code modal state, either scanned from a file or parsed from Grbl's [GC:]
// report. Words are kept as Grbl prints them ("G21", "M3", ...).
struct ModalState
{
    QString motion = QStringLiteral("G0");
    QString wcs = QStringLiteral("G54");
    QString plane = QStringLiteral("G17");
    QString units = QStringLiteral("G21");
    QString distance = QStringLiteral("G90");
    QString arcDistance = QStringLiteral("G91.1");
    QString feedMode = QStringLiteral("G94");
    QString spindle = QStringLiteral("M5");
    bool flood = false; // M8
    bool mist = false;  // M7
    int tool = 0;
    double feed = 0;  // as written in the file (file scan) or as reported (from [GC:])
    double speed = 0; // S

    // File scan only: which groups the file set explicitly (otherwise the
    // machine's current setting applies and must not be overridden).
    bool wcsSet = false, unitsSet = false, planeSet = false, arcDistanceSet = false;
    bool offsetsChanged = false; // G92 / G10 seen: offsets differ from the start of the file

    // File scan only: tool position after the scanned lines, in file units
    // and work coordinates (X, Y, Z, A).
    std::array<double, 4> pos{0, 0, 0, 0};
    std::array<bool, 4> posKnown{false, false, false, false};
    double maxZ = 0;       // highest absolute Z reached so far
    bool maxZKnown = false;

    bool inches() const { return units == QLatin1String("G20"); }
    bool spindleOn() const { return spindle == QLatin1String("M3") || spindle == QLatin1String("M4"); }
};

// Parses the body of a [GC:...] report, e.g. "G0 G54 G17 G21 G90 G94 M5 M9 T0 F0 S0".
ModalState parseModalReport(const QString &gc);

// Modal state and position after executing job lines [0, endIndex).
ModalState scanModalState(const GCodeJob &job, int endIndex);

struct ToolChange
{
    int jobIndex = -1;  // job line containing M6
    int tool = -1;      // T number (on the M6 line or selected before it), -1 if unknown
    bool beforeMotion = false; // no axis motion happens before this M6
};

QVector<ToolChange> findToolChanges(const GCodeJob &job);

// Tool descriptions from CAM comments such as "(T2 D=3.175 CR=0 - flat end mill)".
QHash<int, QString> toolDescriptions(const QStringList &sourceLines);

// The line with any M6 word removed (empty if nothing else was on it).
QByteArray removeM6(const QByteArray &line);

// True for an M6 word in a comment-free line.
bool hasM6(const QByteArray &line);

// Lines [from, to) of job, with the M6 word removed from the first line if
// stripM6 is set, preceded by preamble lines (attributed to the source line
// just before 'from').
GCodeJob sliceJob(const GCodeJob &job, int from, int to, const QStringList &preamble, bool stripM6);

struct ToolChangeResume
{
    ModalState modal;            // from [GC:] when the job reached the M6
    Axes wpos{};                 // work position at that time (mm)
    double safeMachineZ = 0;     // machine Z to travel at (mm), see JobRunner
    int axisCount = 3;
    double spindleDelaySec = 4;
    bool reportInches = false;   // $13=1: [GC:] F is in inch/min
};

// Moves back to where the job stopped and restores spindle, coolant, feed and
// modal state, after the operator has changed the tool (and perhaps re-zeroed Z).
QStringList toolChangeResumePreamble(const ToolChangeResume &r);

// Puts the machine into the state the file is in just before 'startIndex':
// modal state, spindle, coolant, then moves to the start point via safeZ
// (work coordinates, file units).
QStringList resumeFromLinePreamble(const ModalState &state, double safeZ, double spindleDelaySec);

// True if line relies on a modal arc (G2/G3 in effect, axis words but no
// motion word): it can't be the first line after a resume.
bool continuesModalArc(const ModalState &state, const QByteArray &line);

// True if any line from 'from' on moves an axis.
bool hasMotionFrom(const GCodeJob &job, int from);
