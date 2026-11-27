#include "probeprograms.h"

#include "gcodejob.h"

namespace ProbePrograms {

namespace {

QString n(double v)
{
    return gcodeNumber(v, 3);
}

QStringList zSequence(double zOffset)
{
    return {
        QStringLiteral("G21 G90 G94"),
        QStringLiteral("G10 P0 L20 Z0"),
        QStringLiteral("G38.2 Z-25 F100"),
        QStringLiteral("G4 P0.4"),
        QStringLiteral("G10 P0 L20 Z%1").arg(n(zOffset)),
        QStringLiteral("$J=G91G21Z5F1000"),
    };
}

// The XYZ plate sequence shared by XYZ and Auto (OpenBuilds probev2.js / holefinder.js).
QStringList xyzSequence(double xoff, double yoff, double z, const QString &dwell)
{
    return {
        QStringLiteral("G21 G90 G94"),
        QStringLiteral("G10 P0 L20 X0 Y0 Z0"),
        QStringLiteral("G0 X22.5 Y22.5"),
        QStringLiteral("G38.2 Z-25 F100"),
        dwell,
        QStringLiteral("G10 P0 L20 Z%1").arg(n(z)),
        QStringLiteral("G0 Z%1").arg(n(z + 5)),
        QStringLiteral("G0 X-20 Y10"),
        QStringLiteral("G0 Z%1").arg(n(z - 6)),
        QStringLiteral("G38.2 X25 F100"),
        dwell,
        QStringLiteral("G10 P0 L20 X%1").arg(n(xoff)),
        QStringLiteral("G0 X%1").arg(n(xoff - 2)),
        QStringLiteral("G0 Z%1").arg(n(z + 5)),
        QStringLiteral("G0 X15 Y-20"),
        QStringLiteral("G0 Z%1").arg(n(z - 6)),
        QStringLiteral("G38.2 Y25 F100"),
        dwell,
        QStringLiteral("G10 P0 L20 Y%1").arg(n(yoff)),
        QStringLiteral("G0 Y%1").arg(n(yoff - 2)),
        QStringLiteral("G0 Z%1").arg(n(z + 5)),
        QStringLiteral("G0 X0 Y0"),
    };
}

QStringList autoMove(const QString &move, const QString &probe)
{
    return {
        QStringLiteral("G4 P0.3"),
        QStringLiteral("G91"),
        QStringLiteral("G0 %1").arg(move),
        QStringLiteral("G90"),
        QStringLiteral("G38.2 %1 F50").arg(probe),
    };
}

} // namespace

QStringList zPlate(double thickness)
{
    return zSequence(thickness);
}

QStringList program(const Params &p)
{
    const double r = p.bitDiameter / 2;
    const double xoff = -(p.probe.xOffset + r);
    const double yoff = -(p.probe.yOffset + r);
    const double z = p.probe.zOffset;

    switch (p.mode) {
    case Mode::Z:
        return zSequence(z);
    case Mode::X:
        return {
            QStringLiteral("G21 G90 G94"),
            QStringLiteral("G10 P0 L20 X0"),
            QStringLiteral("G38.2 X25 F100"),
            QStringLiteral("G4 P0.4"),
            QStringLiteral("G10 P0 L20 X%1").arg(n(xoff)),
            QStringLiteral("G0 X%1").arg(n(xoff - 2)),
        };
    case Mode::Y:
        return {
            QStringLiteral("G21 G90 G94"),
            QStringLiteral("G10 P0 L20 Y0"),
            QStringLiteral("G38.2 Y25 F100"),
            QStringLiteral("G4 P0.4"),
            QStringLiteral("G10 P0 L20 Y%1").arg(n(yoff)),
            QStringLiteral("G0 Y%1").arg(n(yoff - 2)),
        };
    case Mode::XYZ:
        break;
    }

    QStringList out = xyzSequence(xoff, yoff, z, QStringLiteral("G4 P0.4"));
    // The plate sits on the front-left corner of the stock; move zero to the
    // chosen corner (or centre).
    double sx = 0, sy = 0;
    switch (p.corner) {
    case Corner::FrontLeft: break;
    case Corner::FrontRight: sx = p.stockWidth; break;
    case Corner::RearLeft: sy = p.stockLength; break;
    case Corner::RearRight: sx = p.stockWidth; sy = p.stockLength; break;
    case Corner::Centre: sx = p.stockWidth / 2; sy = p.stockLength / 2; break;
    }
    if (sx != 0 || sy != 0) {
        out << QStringLiteral("G10 P0 L20 X%1").arg(n(-sx));
        out << QStringLiteral("G10 P0 L20 Y%1").arg(n(-sy));
        out << QStringLiteral("G0 X0 Y0");
    }
    return out;
}

QStringList autoStart(const Probe &probe)
{
    QStringList out = xyzSequence(-probe.xOffset, -probe.yOffset, probe.zOffset, QStringLiteral("G4 P0.3"));
    out << QStringLiteral("G0 X4 Y4") << QStringLiteral("G0 Z1") << QStringLiteral("G38.2 X10 F50");
    return out;
}

QStringList autoNext(AutoState &s, double px, double py)
{
    ++s.step;
    switch (s.step) {
    case 1: // probed the right wall of the hole
        s.right = px;
        return autoMove(QStringLiteral("X-1"), QStringLiteral("X-10"));
    case 2:
        s.left = px;
        return autoMove(QStringLiteral("X%1").arg(n((s.right - s.left) / 2)), QStringLiteral("Y10"));
    case 3:
        s.farY = py;
        return autoMove(QStringLiteral("Y-1"), QStringLiteral("Y-10"));
    case 4:
        s.nearY = py;
        s.cY = s.farY - s.nearY;
        return autoMove(QStringLiteral("Y%1").arg(n(s.cY / 2)), QStringLiteral("X-10"));
    case 5:
        s.left = px;
        return autoMove(QStringLiteral("X1"), QStringLiteral("X10"));
    case 6:
        s.right = px;
        s.cX = s.right - s.left;
        s.done = true; // the final program moves to the centre and sets zero; no more probing
        return {
            QStringLiteral("G4 P0.3"),
            QStringLiteral("G91"),
            QStringLiteral("G0 X%1").arg(n(-s.cX / 2)),
            QStringLiteral("G90"),
            QStringLiteral("G10 P0 L20 X0 Y0"),
            QStringLiteral("G0 Z%1").arg(n(s.zOffset + 5)),
        };
    default:
        s.done = true;
        return {};
    }
}

} // namespace ProbePrograms
