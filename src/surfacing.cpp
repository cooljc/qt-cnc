#include "surfacing.h"

#include "gcodejob.h"

#include <algorithm>
#include <cmath>

namespace Surfacing {

QStringList generate(Params p)
{
    auto n = [](double v) { return gcodeNumber(v, 4); };
    p.finalDepth = std::max(0.0, p.finalDepth);
    if (p.depthPerPass <= 0)
        p.depthPerPass = std::max(p.finalDepth, 0.1);
    const double r = p.toolDiameter / 2;
    const QChar P = p.alongX ? QLatin1Char('X') : QLatin1Char('Y'); // primary: along the raster lines
    const QChar S = p.alongX ? QLatin1Char('Y') : QLatin1Char('X'); // secondary: stepover direction
    const double pSize = p.alongX ? p.width : p.length;
    const double sSize = p.alongX ? p.length : p.width;
    const double startP = r, startS = r;
    const double endP = std::max(startP, pSize - r);
    const double endS = std::max(startS, sSize - r);
    const double lineOver = std::max(0.01, p.toolDiameter * p.stepoverPct / 100);
    const QString safe = n(p.safeZ);

    QStringList out;
    out << QStringLiteral("; Surfacing / Flattening Operation");
    out << QStringLiteral("; Endmill Diameter: %1mm").arg(n(p.toolDiameter));
    out << QStringLiteral("; Stepover: %1%, Feedrate: %2mm/min").arg(n(p.stepoverPct), n(p.feed));
    out << QStringLiteral("; X: %1, Y: %2, Z: %3").arg(n(p.width), n(p.length), n(p.finalDepth));
    out << QStringLiteral("G54; Work Coordinates");
    out << QStringLiteral("G21; mm-mode");
    out << QStringLiteral("G90; Absolute Positioning");
    out << QStringLiteral("M3 S%1; Spindle On").arg(n(p.rpm));
    if (p.coolant)
        out << QStringLiteral("M8 ;  Coolant On");
    out << QStringLiteral("G4 P1.8; Wait for spindle to come up to speed");
    out << QStringLiteral("G0 Z%1 ; Move to Safe Height").arg(safe);
    out << QStringLiteral("G0 X0 Y0; Move to origin position");
    out << QStringLiteral("G1 F%1 ; Set feedrate").arg(n(p.feed));

    // Depth passes: the last one goes exactly to the final depth.
    QVector<double> depths;
    for (double q = p.depthPerPass; q < p.finalDepth + p.depthPerPass - 1e-9; q += p.depthPerPass)
        depths << std::min(q, p.finalDepth);
    if (depths.isEmpty())
        depths << p.finalDepth;

    // Raster rows across the secondary axis, the last one at the far edge.
    QVector<double> rows;
    for (double i = startS; i < endS - 1e-6; i += lineOver)
        rows << i;
    rows << endS;

    for (double depth : depths) {
        const QString z = n(-depth);
        out << QString();
        out << QStringLiteral("G0 %1%2 %3%4 Z%5 ; Move to start Position").arg(P).arg(n(startP)).arg(S).arg(n(startS)).arg(safe);
        out << QStringLiteral("G1 %1%2 %3%4 Z%5; Plunge").arg(P).arg(n(startP)).arg(S).arg(n(startS)).arg(z);
        bool forward = true;
        for (double i : rows) {
            const double a = forward ? startP : endP;
            const double b = forward ? endP : startP;
            out << QStringLiteral("G1 %1%2").arg(S).arg(n(i));
            out << QStringLiteral("G1 %1%2 %3%4 Z%5").arg(P).arg(n(a)).arg(S).arg(n(i)).arg(z);
            out << QStringLiteral("G1 %1%2 %3%4 Z%5").arg(P).arg(n(b)).arg(S).arg(n(i)).arg(z);
            forward = !forward;
        }
        out << QStringLiteral("G0 Z%1; Pass complete, lifting to Z Safe height").arg(safe);
        if (p.framing) {
            out << QStringLiteral("; Framing pass");
            out << QStringLiteral("G0 %1%2 %3%4 Z%5").arg(P).arg(n(startP)).arg(S).arg(n(startS)).arg(safe);
            out << QStringLiteral("G1 Z%1").arg(z);
            out << QStringLiteral("G1 %1%2 %3%4 Z%5").arg(P).arg(n(startP)).arg(S).arg(n(endS)).arg(z);
            out << QStringLiteral("G0 Z%1").arg(safe);
            out << QStringLiteral("G0 %1%2 %3%4").arg(P).arg(n(endP)).arg(S).arg(n(endS));
            out << QStringLiteral("G1 Z%1").arg(z);
            out << QStringLiteral("G1 %1%2 %3%4 Z%5").arg(P).arg(n(endP)).arg(S).arg(n(startS)).arg(z);
            out << QStringLiteral("G0 Z%1").arg(safe);
            out << QStringLiteral("G0 X0 Y0");
        }
    }
    out << QStringLiteral("M5 S0");
    if (p.coolant)
        out << QStringLiteral("M9 ;  Coolant Off");
    return out;
}

} // namespace Surfacing
