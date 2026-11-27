#pragma once

#include <QStringList>

// G-code for OpenBuilds-style probing (XYZ Probe Plus, Z touch plate, custom
// probes), matching OpenBuilds CONTROL's probe wizard - except that each
// program starts with G21 G90 G94, as it may run during a tool change with
// the job's G91 or G93 still in effect.
namespace ProbePrograms {

struct Probe
{
    // Distance from the plate's contact faces to where the work zero is,
    // as OpenBuilds defines them: XYZ Probe Plus 10/10/9, Custom 6/6/8,
    // Z plate 0/0/<thickness>.
    double xOffset = 10;
    double yOffset = 10;
    double zOffset = 9;
};

enum class Mode { XYZ, X, Y, Z };
enum class Corner { FrontLeft, FrontRight, RearLeft, RearRight, Centre };

struct Params
{
    Probe probe;
    Mode mode = Mode::XYZ;
    double bitDiameter = 6.35; // mm; not used for Z
    Corner corner = Corner::FrontLeft;
    double stockWidth = 200;   // X, for corners other than front-left
    double stockLength = 200;  // Y
};

QStringList program(const Params &p);

// "Auto" mode for the XYZ Probe Plus: probes the plate (Z, X, Y), then finds
// the centre of its 12 mm hole, so the bit diameter need not be known.
// autoStart() is the first program; after each program, call autoNext() with
// the step just finished (starting at 1) and the machine-coordinate probe
// result of its last G38.2. It returns the next program; 'done' is set when
// that program is the last one (it has no probe move).
struct AutoState
{
    int step = 0; // last finished step
    double zOffset = 9;
    double left = 0, right = 0, nearY = 0, farY = 0;
    double cX = 0, cY = 0;
    bool done = false;
    double bitDiameter() const { return 12 - (cX + cY) / 2; }
};
QStringList autoStart(const Probe &probe);
QStringList autoNext(AutoState &state, double probeX, double probeY);

// Z only with a touch plate of the given thickness (used at tool changes).
QStringList zPlate(double thickness);

} // namespace ProbePrograms
