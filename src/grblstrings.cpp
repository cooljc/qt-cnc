// Generated from OpenBuilds-CONTROL grblStrings.js by tools/gen_grblstrings.sh - do not edit by hand.
#include "grblstrings.h"
#include <QHash>

namespace GrblStrings {

static const QHash<int, QString> &errorTable()
{
    static const QHash<int, QString> t = {
        {0, QStringLiteral("No error")},
        {1, QStringLiteral("G-code words consist of a letter and a value. Letter was not found.")},
        {2, QStringLiteral("Missing the expected G-code word value or numeric value format is not valid.")},
        {3, QStringLiteral("'$' system command was not recognized or supported.")},
        {4, QStringLiteral("Negative value received for an expected positive value.")},
        {5, QStringLiteral("Homing cycle failure. Homing is not configured via settings.")},
        {6, QStringLiteral("Step pulse time must be greater or equal to 2 microseconds.")},
        {7, QStringLiteral("A settings read failed. Auto-restoring affected settings to default values.")},
        {8, QStringLiteral("'$' command cannot be used unless controller state is IDLE. Ensures smooth operation during a job.")},
        {9, QStringLiteral("G-code commands are locked out during alarm or jog state.")},
        {10, QStringLiteral("Soft limits cannot be enabled without homing also enabled.")},
        {11, QStringLiteral("Max characters per line exceeded. Received command line was not executed.")},
        {12, QStringLiteral("'$' setting value causes the step rate to exceed the maximum supported.")},
        {13, QStringLiteral("Safety door detected as opened and door state initiated.")},
        {14, QStringLiteral("Build info or startup line exceeded line length limit. Line not stored.")},
        {15, QStringLiteral("Jog target exceeds machine travel. Jog command has been ignored.")},
        {16, QStringLiteral("Jog command has no '=' or contains prohibited G-code.")},
        {17, QStringLiteral("Laser mode requires PWM output.")},
        {18, QStringLiteral("Reset asserted.")},
        {19, QStringLiteral("Non positive value.")},
        {20, QStringLiteral("Unsupported or invalid G-code command found in block.")},
        {21, QStringLiteral("More than one G-code command from same modal group found in block.")},
        {22, QStringLiteral("Feed rate has not yet been set or is undefined.")},
        {23, QStringLiteral("G-code command in block requires an integer value.")},
        {24, QStringLiteral("More than one G-code command that requires axis words found in block.")},
        {25, QStringLiteral("Repeated G-code word found in block.")},
        {26, QStringLiteral("No axis words found in block for G-code command or current modal state which requires them.")},
        {27, QStringLiteral("Line number value is invalid.")},
        {28, QStringLiteral("G-code command is missing a required value word.")},
        {29, QStringLiteral("G59.x work coordinate systems are not supported.")},
        {30, QStringLiteral("G53 only allowed with G0 and G1 motion modes.")},
        {31, QStringLiteral("Axis words found in block when no command or current modal state uses them.")},
        {32, QStringLiteral("G2 and G3 arcs require at least one in-plane axis word.")},
        {33, QStringLiteral("Motion command target is invalid.")},
        {34, QStringLiteral("Arc radius value is invalid.")},
        {35, QStringLiteral("G2 and G3 arcs require at least one in-plane offset word.")},
        {36, QStringLiteral("Unused value words found in block.")},
        {37, QStringLiteral("G43.1 dynamic tool length offset is not assigned to configured tool length axis.")},
        {38, QStringLiteral("Tool number greater than max supported value or undefined tool selected.")},
        {39, QStringLiteral("Value out of range.")},
        {40, QStringLiteral("G-code command not allowed when tool change is pending.")},
        {41, QStringLiteral("Spindle not running when motion commanded in CSS or spindle sync mode.")},
        {42, QStringLiteral("Plane must be ZX for threading.")},
        {43, QStringLiteral("Max. feed rate exceeded.")},
        {44, QStringLiteral("RPM out of range.")},
        {45, QStringLiteral("Only homing is allowed when a limit switch is engaged.")},
        {46, QStringLiteral("Home machine to continue.")},
        {47, QStringLiteral("ATC: current tool is not set. Set current tool with M61.")},
        {48, QStringLiteral("Value word conflict.")},
        {49, QStringLiteral("Power on self test failed. A hard reset is required.")},
        {50, QStringLiteral("Emergency stop active.")},
        {51, QStringLiteral("Motor fault.")},
        {52, QStringLiteral("Setting value is out of range.")},
        {53, QStringLiteral("Setting is not available, possibly due to limited driver support.")},
        {54, QStringLiteral("Retract position is less than drill depth.")},
        {55, QStringLiteral("Attempt to home two auto squared axes at the same time.")},
        {56, QStringLiteral("Coordinate system is locked.")},
        {60, QStringLiteral("SD Card mount failed.")},
        {61, QStringLiteral("SD Card file open/read failed.")},
        {62, QStringLiteral("SD Card directory listing failed.")},
        {63, QStringLiteral("SD Card directory not found.")},
        {64, QStringLiteral("SD Card file empty.")},
        {77, QStringLiteral("Authentication required.")},
        {78, QStringLiteral("Access denied.")},
        {79, QStringLiteral("Not allowed while critical event is active.")},
    };
    return t;
}

static const QHash<int, QString> &alarmTable()
{
    static const QHash<int, QString> t = {
        {0, QStringLiteral("no alarm")},
        {1, QStringLiteral("Hard limit triggered. Machine position is likely lost due to sudden and immediate halt. Re-homing is highly recommended.")},
        {2, QStringLiteral("G-code motion target exceeds machine travel. Machine position safely retained. Alarm may be unlocked.")},
        {3, QStringLiteral("Reset while in motion. Grbl cannot guarantee position. Lost steps are likely. Re-homing is highly recommended.")},
        {4, QStringLiteral("Probe fail. The probe is not in the expected initial state before starting probe cycle, where G38.2 and G38.3 is not triggered and G38.4 and G38.5 is triggered.")},
        {5, QStringLiteral("Probe fail. Probe did not contact the workpiece within the programmed travel for G38.2 and G38.4.")},
        {6, QStringLiteral("Homing fail. Reset during active homing cycle.")},
        {7, QStringLiteral("Homing fail. Safety door was opened during active homing cycle.")},
        {8, QStringLiteral("Homing fail. Cycle failed to clear limit switch when pulling off. Try increasing pull-off setting or check wiring.")},
        {9, QStringLiteral("Homing fail. Could not find limit switch within search distance. Defined as 1.5 * max_travel on search and 5 * pulloff on locate phases.")},
        {10, QStringLiteral("EStop asserted. Clear and reset")},
        {11, QStringLiteral("Homing required. Execute homing command ($H) to continue.")},
        {12, QStringLiteral("Limit switch engaged. Clear before continuing.")},
        {13, QStringLiteral("Probe protection triggered. Clear before continuing.")},
        {14, QStringLiteral("Spindle at speed timeout. Clear before continuing.")},
        {15, QStringLiteral("Homing fail. Could not find second limit switch for auto squared axis within search distances. Try increasing max travel, decreasing pull-off distance, or check wiring.")},
        {16, QStringLiteral("Power on selftest (POS) failed.")},
        {17, QStringLiteral("Motor fault.")},
        {18, QStringLiteral("Homing fail. Bad configuration.")},
    };
    return t;
}

QString error(int code)
{
    return errorTable().value(code, QStringLiteral("Unknown error"));
}

QString alarm(int code)
{
    return alarmTable().value(code, QStringLiteral("Unknown alarm"));
}

} // namespace GrblStrings
