#include "gcodeparser.h"

#include "gcodejob.h"

#include <QSet>
#include <algorithm>
#include <cctype>
#include <cmath>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kArcTolerance = 0.01; // mm max chord deviation

struct Word
{
    char letter;
    double value;
};

// Splits "G1X10.5 Y-2" into words. Returns false on malformed input.
bool tokenize(const QString &line, QVector<Word> &words)
{
    words.clear();
    const QByteArray b = line.toLatin1().toUpper();
    int i = 0;
    const int n = b.size();
    while (i < n) {
        const char c = b.at(i);
        if (c == ' ' || c == '\t') {
            ++i;
            continue;
        }
        if (c < 'A' || c > 'Z')
            return false;
        ++i;
        while (i < n && (b.at(i) == ' ' || b.at(i) == '\t'))
            ++i;
        int start = i;
        while (i < n && (std::isdigit(static_cast<unsigned char>(b.at(i))) || b.at(i) == '.' || b.at(i) == '-' || b.at(i) == '+'))
            ++i;
        bool ok = false;
        const double v = b.mid(start, i - start).toDouble(&ok);
        if (!ok)
            return false;
        words.append({c, v});
    }
    return true;
}

class Builder
{
public:
    explicit Builder(Toolpath &tp) : m_tp(tp) {}

    void segment(const double a[3], const double b[3], int type, int line)
    {
        const float data[10] = {float(a[0]), float(a[1]), float(a[2]), float(type), float(line),
                                float(b[0]), float(b[1]), float(b[2]), float(type), float(line)};
        for (float f : data)
            m_tp.vertices.append(f);
        include(a);
        include(b);
        const double len = std::sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1])
                                     + (b[2] - a[2]) * (b[2] - a[2]));
        if (type == Toolpath::Rapid)
            m_tp.rapidLength += len;
        else
            m_tp.feedLength += len;
    }

private:
    void include(const double p[3])
    {
        const QVector3D v{float(p[0]), float(p[1]), float(p[2])};
        if (m_tp.empty) {
            m_tp.min = m_tp.max = v;
            m_tp.empty = false;
            return;
        }
        m_tp.min.setX(std::min(m_tp.min.x(), v.x()));
        m_tp.min.setY(std::min(m_tp.min.y(), v.y()));
        m_tp.min.setZ(std::min(m_tp.min.z(), v.z()));
        m_tp.max.setX(std::max(m_tp.max.x(), v.x()));
        m_tp.max.setY(std::max(m_tp.max.y(), v.y()));
        m_tp.max.setZ(std::max(m_tp.max.z(), v.z()));
    }

    Toolpath &m_tp;
};

} // namespace

Toolpath parseToolpath(const QStringList &lines)
{
    Toolpath tp;
    tp.sourceLineCount = int(lines.size());
    Builder builder(tp);
    QSet<QString> warnings;

    double pos[3] = {0, 0, 0};
    bool absolute = true;      // G90 / G91
    bool arcAbsolute = false;  // G90.1 / G91.1
    double scale = 1.0;        // G21 mm / G20 inch
    int plane = 17;            // G17 / G18 / G19
    int motion = 0;            // 0,1,2,3, 38 (probe) or -1 (none, after G80)

    QVector<Word> words;
    for (int ln = 0; ln < lines.size(); ++ln) {
        const QString s = stripGCodeComments(lines.at(ln));
        if (s.isEmpty() || s.startsWith(QLatin1Char('$')))
            continue;
        if (!tokenize(s, words)) {
            warnings.insert(QStringLiteral("Could not parse line %1: %2").arg(ln + 1).arg(s));
            continue;
        }

        bool has[3] = {false, false, false};
        double axis[3] = {0, 0, 0};
        bool hasIJK[3] = {false, false, false};
        double ijk[3] = {0, 0, 0};
        bool hasR = false;
        double r = 0;
        bool nonModalSkip = false; // G53, G28, G30, G92 etc. - axis words are not a normal move

        for (const Word &w : words) {
            switch (w.letter) {
            case 'G': {
                const int code10 = int(std::lround(w.value * 10));
                switch (code10) {
                case 0: motion = 0; break;
                case 10: motion = 1; break;
                case 20: motion = 2; break;
                case 30: motion = 3; break;
                case 382: case 383: case 384: case 385: motion = 38; break;
                case 800: motion = -1; break;
                case 170: plane = 17; break;
                case 180: plane = 18; break;
                case 190: plane = 19; break;
                case 200: scale = 25.4; break;
                case 210: scale = 1.0; break;
                case 900: absolute = true; break;
                case 910: absolute = false; break;
                case 901: arcAbsolute = true; break;
                case 911: arcAbsolute = false; break;
                case 530:
                    nonModalSkip = true;
                    warnings.insert(QStringLiteral("G53 (machine coordinate) moves are not drawn."));
                    break;
                case 280: case 281: case 300: case 301: case 920: case 921: case 922: case 923:
                    nonModalSkip = true;
                    warnings.insert(QStringLiteral("G%1 is not simulated; the preview may be offset after it.").arg(w.value));
                    break;
                case 100:
                    nonModalSkip = true; // G10 L2/L20 - coordinate system data, not motion
                    break;
                case 40: // G4 dwell
                    nonModalSkip = true;
                    break;
                default:
                    break;
                }
                break;
            }
            case 'X': has[0] = true; axis[0] = w.value * scale; break;
            case 'Y': has[1] = true; axis[1] = w.value * scale; break;
            case 'Z': has[2] = true; axis[2] = w.value * scale; break;
            case 'I': hasIJK[0] = true; ijk[0] = w.value * scale; break;
            case 'J': hasIJK[1] = true; ijk[1] = w.value * scale; break;
            case 'K': hasIJK[2] = true; ijk[2] = w.value * scale; break;
            case 'R': hasR = true; r = w.value * scale; break;
            default: break;
            }
        }

        if (nonModalSkip || !(has[0] || has[1] || has[2]) || motion < 0)
            continue;

        double target[3];
        for (int a = 0; a < 3; ++a)
            target[a] = has[a] ? (absolute ? axis[a] : pos[a] + axis[a]) : pos[a];

        if (motion == 0 || motion == 1 || motion == 38) {
            builder.segment(pos, target, motion == 0 ? Toolpath::Rapid : Toolpath::Feed, ln);
        } else {
            // Arc. Map the plane onto (a0, a1) in-plane axes and a2 linear axis.
            int a0 = 0, a1 = 1, a2 = 2;
            if (plane == 18) { a0 = 2; a1 = 0; a2 = 1; }
            else if (plane == 19) { a0 = 1; a1 = 2; a2 = 0; }
            const bool cw = (motion == 2);

            double c0, c1;
            if (hasR) {
                // Same construction Grbl uses (gcode.c).
                const double x = target[a0] - pos[a0];
                const double y = target[a1] - pos[a1];
                double h = 4.0 * r * r - x * x - y * y;
                const double d = std::hypot(x, y);
                if (h < 0 || d == 0) {
                    warnings.insert(QStringLiteral("Invalid arc radius on line %1.").arg(ln + 1));
                    builder.segment(pos, target, Toolpath::Feed, ln);
                    std::copy(target, target + 3, pos);
                    continue;
                }
                h = -std::sqrt(h) / d;
                if (!cw)
                    h = -h;
                if (r < 0)
                    h = -h;
                c0 = pos[a0] + 0.5 * (x - y * h);
                c1 = pos[a1] + 0.5 * (y + x * h);
            } else {
                const double o0 = hasIJK[a0] ? ijk[a0] : 0.0;
                const double o1 = hasIJK[a1] ? ijk[a1] : 0.0;
                if (arcAbsolute) {
                    c0 = o0;
                    c1 = o1;
                } else {
                    c0 = pos[a0] + o0;
                    c1 = pos[a1] + o1;
                }
            }

            const double radius = std::hypot(pos[a0] - c0, pos[a1] - c1);
            const double start = std::atan2(pos[a1] - c1, pos[a0] - c0);
            const double end = std::atan2(target[a1] - c1, target[a0] - c0);
            double sweep = end - start;
            if (cw) {
                if (sweep >= -1e-9)
                    sweep -= 2 * kPi;
            } else {
                if (sweep <= 1e-9)
                    sweep += 2 * kPi;
            }

            int steps = 1;
            if (radius > 1e-6) {
                const double chord = 2.0 * std::sqrt(std::max(0.0, 2.0 * radius * kArcTolerance - kArcTolerance * kArcTolerance));
                const double arcLen = std::fabs(sweep) * radius;
                steps = int(std::ceil(arcLen / std::max(chord, 1e-3)));
                steps = std::max(steps, int(std::ceil(std::fabs(sweep) / (kPi / 36)))); // at least every 5 degrees
                steps = std::clamp(steps, 1, 4000);
            }

            double prev[3] = {pos[0], pos[1], pos[2]};
            for (int i = 1; i <= steps; ++i) {
                double p[3];
                if (i == steps) {
                    std::copy(target, target + 3, p);
                } else {
                    const double t = double(i) / steps;
                    const double ang = start + sweep * t;
                    p[a0] = c0 + radius * std::cos(ang);
                    p[a1] = c1 + radius * std::sin(ang);
                    p[a2] = pos[a2] + (target[a2] - pos[a2]) * t;
                }
                builder.segment(prev, p, Toolpath::Feed, ln);
                std::copy(p, p + 3, prev);
            }
        }
        std::copy(target, target + 3, pos);
    }

    tp.warnings = QStringList(warnings.begin(), warnings.end());
    tp.warnings.sort();
    return tp;
}
