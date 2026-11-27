#pragma once

#include <QStringList>

// Surfacing / flattening toolpath, as OpenBuilds CONTROL's surfacing wizard
// generates it (raster with alternating direction, optional framing pass),
// with one fix: the last row is placed exactly at the far edge so no strip
// is left uncut.
namespace Surfacing {

struct Params
{
    double toolDiameter = 22;  // mm
    double stepoverPct = 40;
    double feed = 800;         // mm/min
    double rpm = 1000;
    double width = 200;        // X
    double length = 300;       // Y
    double depthPerPass = 3;
    double finalDepth = 3;
    bool coolant = true;
    bool framing = true;
    bool alongX = true;        // raster lines run along X
    double safeZ = 10;
};

QStringList generate(Params p);

} // namespace Surfacing
