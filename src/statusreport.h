#pragma once

#include <QString>
#include <array>
#include <optional>

constexpr int kMaxAxes = 6;
using Axes = std::array<double, kMaxAxes>;

// One parsed Grbl 1.1 / grblHAL real-time status report, e.g.
//   <Idle|MPos:0.000,0.000,0.000|Bf:15,128|FS:0,0|WCO:0.000,0.000,0.000>
// Fields that were not present in the report have their has* flag false.
struct StatusReport
{
    QString state;        // "Idle", "Run", "Hold", "Jog", "Alarm", "Door", "Check", "Home", "Sleep", "Tool"
    int subState = -1;    // e.g. Hold:0 -> 0

    int axisCount = 0;    // number of values in MPos/WPos
    bool hasMPos = false;
    bool hasWPos = false;
    Axes mpos{};
    Axes wpos{};

    bool hasWco = false;
    Axes wco{};

    bool hasOverrides = false;
    int feedOverride = 100;
    int rapidOverride = 100;
    int spindleOverride = 100;

    bool hasFeed = false;  // FS: or F:
    double feed = 0;
    bool hasSpindle = false;
    double spindle = 0;

    bool hasBuffer = false;
    int plannerFree = 0;
    int rxFree = 0;

    int lineNumber = -1;   // Ln:

    QString pins;          // Pn: (absent means no pins triggered)
    bool hasAccessories = false;
    QString accessories;   // A: (S=spindle CW, C=CCW, F=flood, M=mist)
};

std::optional<StatusReport> parseStatusReport(const QString &line);
