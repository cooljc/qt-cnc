#include "jobplanner.h"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace {

QString num(double v)
{
    QString s = QString::number(v, 'f', 4);
    if (s.contains(QLatin1Char('.'))) {
        while (s.endsWith(QLatin1Char('0')))
            s.chop(1);
        if (s.endsWith(QLatin1Char('.')))
            s.chop(1);
    }
    if (s == QLatin1String("-0"))
        s = QStringLiteral("0");
    return s;
}

const QRegularExpression &wordRe()
{
    static const QRegularExpression re(QStringLiteral("([A-Z])\\s*([-+]?(?:\\d+\\.?\\d*|\\.\\d+))"));
    return re;
}

const QRegularExpression &m6Re()
{
    static const QRegularExpression re(QStringLiteral("(?<![A-Z])M0*6(?![0-9.])"), QRegularExpression::CaseInsensitiveOption);
    return re;
}

QString gWord(double code)
{
    // 0 -> "G0", 91.1 -> "G91.1", 38.2 -> "G38.2"
    return QLatin1Char('G') + num(code);
}

struct Words
{
    QVector<double> g;
    QVector<int> m;
    std::array<double, 4> axis{};
    std::array<bool, 4> hasAxis{};
    bool hasF = false, hasS = false, hasT = false;
    double f = 0, s = 0;
    int t = 0;

    bool anyAxis() const { return hasAxis[0] || hasAxis[1] || hasAxis[2] || hasAxis[3]; }
    bool hasG(double code) const
    {
        return std::any_of(g.cbegin(), g.cend(), [code](double v) { return std::abs(v - code) < 1e-6; });
    }
};

Words parseWords(const QString &line)
{
    Words w;
    static const QString axes = QStringLiteral("XYZA");
    auto it = wordRe().globalMatch(line.toUpper());
    while (it.hasNext()) {
        const auto m = it.next();
        const QChar letter = m.captured(1).at(0);
        const double v = m.captured(2).toDouble();
        const int ai = axes.indexOf(letter);
        if (letter == QLatin1Char('G')) {
            w.g.append(v);
        } else if (letter == QLatin1Char('M')) {
            w.m.append(int(v));
        } else if (ai >= 0) {
            w.axis[ai] = v;
            w.hasAxis[ai] = true;
        } else if (letter == QLatin1Char('F')) {
            w.f = v;
            w.hasF = true;
        } else if (letter == QLatin1Char('S')) {
            w.s = v;
            w.hasS = true;
        } else if (letter == QLatin1Char('T')) {
            w.t = int(v);
            w.hasT = true;
        }
    }
    return w;
}

// Applies the modal words of one line to st (and returns whether its axis
// words describe a move in work coordinates).
bool applyModal(ModalState &st, const Words &w)
{
    bool axisMove = w.anyAxis();
    for (double g : w.g) {
        const QString word = gWord(g);
        if (g == 0 || g == 1 || g == 2 || g == 3 || (g > 38 && g < 39) || g == 80)
            st.motion = word;
        else if (g >= 54 && g <= 59.9) {
            st.wcs = word;
            st.wcsSet = true;
        } else if (g == 17 || g == 18 || g == 19) {
            st.plane = word;
            st.planeSet = true;
        } else if (g == 20 || g == 21) {
            st.units = word;
            st.unitsSet = true;
        }
        else if (g == 90 || g == 91)
            st.distance = word;
        else if (std::abs(g - 90.1) < 1e-6 || std::abs(g - 91.1) < 1e-6) {
            st.arcDistance = word;
            st.arcDistanceSet = true;
        }
        else if (g == 93 || g == 94)
            st.feedMode = word;
        else if (g == 4 || g == 10 || g == 28 || g == 30 || g == 53 || g == 92 || (g > 28 && g < 29)
                 || (g > 30 && g < 31) || (g > 92 && g < 93)) {
            axisMove = false; // dwell / offsets / predefined positions / machine coordinates
            if (g == 10 || g == 92)
                st.offsetsChanged = true;
        }
    }
    for (int m : w.m) {
        if (m == 3 || m == 4 || m == 5)
            st.spindle = QStringLiteral("M%1").arg(m);
        else if (m == 7)
            st.mist = true;
        else if (m == 8)
            st.flood = true;
        else if (m == 9)
            st.mist = st.flood = false;
        else if (m == 2 || m == 30) {
            st.spindle = QStringLiteral("M5");
            st.mist = st.flood = false;
        }
    }
    if (w.hasF)
        st.feed = w.f;
    if (w.hasS)
        st.speed = w.s;
    if (w.hasT)
        st.tool = w.t;
    return axisMove;
}

} // namespace

ModalState parseModalReport(const QString &gc)
{
    ModalState st;
    st.flood = st.mist = false;
    const QStringList words = gc.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &w : words) {
        if (w.size() < 2)
            continue;
        const QChar l = w.at(0).toUpper();
        const double v = w.mid(1).toDouble();
        if (l == QLatin1Char('G') || l == QLatin1Char('M')) {
            Words one;
            if (l == QLatin1Char('G'))
                one.g.append(v);
            else
                one.m.append(int(v));
            applyModal(st, one);
        } else if (l == QLatin1Char('F')) {
            st.feed = v;
        } else if (l == QLatin1Char('S')) {
            st.speed = v;
        } else if (l == QLatin1Char('T')) {
            st.tool = int(v);
        }
    }
    return st;
}

ModalState scanModalState(const GCodeJob &job, int endIndex)
{
    ModalState st;
    endIndex = std::clamp(endIndex, 0, int(job.lines.size()));
    for (int i = 0; i < endIndex; ++i) {
        const Words w = parseWords(QString::fromLatin1(job.lines.at(i).text));
        const bool machineCoords = w.hasG(53) || w.hasG(28) || w.hasG(30);
        const bool move = applyModal(st, w);
        if (machineCoords) {
            // Moves in machine coordinates leave the work position unknown.
            for (int a = 0; a < 4; ++a) {
                if (w.hasAxis[a] || w.hasG(28) || w.hasG(30))
                    st.posKnown[a] = false;
            }
            continue;
        }
        if (!move)
            continue;
        const bool relative = st.distance == QLatin1String("G91");
        for (int a = 0; a < 4; ++a) {
            if (!w.hasAxis[a])
                continue;
            if (relative) {
                if (st.posKnown[a])
                    st.pos[a] += w.axis[a];
            } else {
                st.pos[a] = w.axis[a];
                st.posKnown[a] = true;
            }
        }
        if (st.posKnown[2] && (!st.maxZKnown || st.pos[2] > st.maxZ)) {
            st.maxZ = st.pos[2];
            st.maxZKnown = true;
        }
    }
    return st;
}

bool hasM6(const QByteArray &line)
{
    return m6Re().match(QString::fromLatin1(line)).hasMatch();
}

QByteArray removeM6(const QByteArray &line)
{
    QString s = QString::fromLatin1(line);
    s.remove(m6Re());
    return s.simplified().toLatin1();
}

QVector<ToolChange> findToolChanges(const GCodeJob &job)
{
    QVector<ToolChange> out;
    int lastTool = -1;
    bool motion = false;
    ModalState st;
    for (int i = 0; i < job.lines.size(); ++i) {
        const QByteArray &text = job.lines.at(i).text;
        const Words w = parseWords(QString::fromLatin1(text));
        if (w.hasT)
            lastTool = w.t;
        if (hasM6(text)) {
            ToolChange tc;
            tc.jobIndex = i;
            tc.tool = lastTool;
            tc.beforeMotion = !motion;
            out.append(tc);
        }
        const bool move = applyModal(st, w);
        if (move || w.hasG(28) || w.hasG(30) || (w.hasG(53) && w.anyAxis()))
            motion = true;
    }
    return out;
}

QHash<int, QString> toolDescriptions(const QStringList &sourceLines)
{
    static const QRegularExpression re(QStringLiteral("^\\s*(?:\\(|;)\\s*T(\\d+)\\b\\s*[-:]?\\s*(.*?)\\s*\\)?\\s*$"),
                                       QRegularExpression::CaseInsensitiveOption);
    QHash<int, QString> out;
    for (const QString &l : sourceLines) {
        const auto m = re.match(l);
        if (!m.hasMatch())
            continue;
        const int t = m.captured(1).toInt();
        if (!out.contains(t) && !m.captured(2).isEmpty())
            out.insert(t, m.captured(2));
    }
    return out;
}

GCodeJob sliceJob(const GCodeJob &job, int from, int to, const QStringList &preamble, bool stripM6)
{
    GCodeJob out;
    out.fileName = job.fileName;
    out.sourceLineCount = job.sourceLineCount;
    from = std::clamp(from, 0, int(job.lines.size()));
    to = std::clamp(to, from, int(job.lines.size()));
    const int preSource = from < job.lines.size() ? std::max(0, job.lines.at(from).sourceLine - 1)
                                                  : std::max(0, job.sourceLineCount - 1);
    for (const QString &p : preamble) {
        const QString s = stripGCodeComments(p);
        if (!s.isEmpty())
            out.lines.append({s.toLatin1(), preSource});
    }
    for (int i = from; i < to; ++i) {
        GCodeJob::Line l = job.lines.at(i);
        if (i == from && stripM6) {
            l.text = removeM6(l.text);
            if (l.text.isEmpty())
                continue;
        }
        out.lines.append(l);
    }
    return out;
}

QStringList toolChangeResumePreamble(const ToolChangeResume &r)
{
    const ModalState &m = r.modal;
    QStringList out;
    // The job's coordinate system first: a reset during the change selects G54.
    out << QStringLiteral("G21 G90 G94 %1").arg(m.wcs);
    out << QStringLiteral("G53 G0 Z%1").arg(num(r.safeMachineZ));
    QString xy = QStringLiteral("G0 X%1 Y%2").arg(num(r.wpos[0]), num(r.wpos[1]));
    if (r.axisCount >= 4)
        xy += QStringLiteral(" A%1").arg(num(r.wpos[3]));
    out << xy;
    if (m.spindleOn()) {
        out << QStringLiteral("%1 S%2").arg(m.spindle, num(m.speed));
        if (r.spindleDelaySec > 0)
            out << QStringLiteral("G4 P%1").arg(num(r.spindleDelaySec));
    }
    if (m.mist)
        out << QStringLiteral("M7");
    if (m.flood)
        out << QStringLiteral("M8");
    // Grbl reports F in mm/min unless $13=1.
    double feedMm = r.reportInches ? m.feed * 25.4 : m.feed;
    const double plunge = feedMm > 0 ? feedMm : 300;
    out << QStringLiteral("G1 Z%1 F%2").arg(num(r.wpos[2]), num(plunge));
    if (feedMm > 0)
        out << QStringLiteral("F%1").arg(num(feedMm));
    out << QStringLiteral("%1 %2 %3 %4 %5").arg(m.units, m.distance, m.plane, m.arcDistance, m.feedMode);
    if (m.motion == QLatin1String("G0"))
        out << QStringLiteral("G0");
    return out;
}

QStringList resumeFromLinePreamble(const ModalState &st, double safeZ, double spindleDelaySec)
{
    QStringList out;
    // Only what the file set itself: a file that never selects a coordinate
    // system or units runs in the machine's current ones, and so must the resume.
    QStringList first;
    if (st.unitsSet)
        first << st.units; // first, so every value below is in the file's units
    if (st.wcsSet)
        first << st.wcs;
    if (st.planeSet)
        first << st.plane;
    if (st.arcDistanceSet)
        first << st.arcDistance;
    first << QStringLiteral("G90 G94");
    out << first.join(QLatin1Char(' '));
    out << QStringLiteral("G0 Z%1").arg(num(safeZ));
    QString xy;
    for (int a : {0, 1, 3}) {
        if (st.posKnown[a])
            xy += QStringLiteral(" %1%2").arg(QLatin1Char("XYZA"[a])).arg(num(st.pos[a]));
    }
    if (!xy.isEmpty())
        out << QStringLiteral("G0") + xy;
    if (st.spindleOn()) {
        out << QStringLiteral("%1 S%2").arg(st.spindle, num(st.speed));
        if (spindleDelaySec > 0)
            out << QStringLiteral("G4 P%1").arg(num(spindleDelaySec));
    } else if (st.speed > 0) {
        out << QStringLiteral("S%1").arg(num(st.speed));
    }
    if (st.mist)
        out << QStringLiteral("M7");
    if (st.flood)
        out << QStringLiteral("M8");
    if (st.posKnown[2] && st.pos[2] < safeZ) {
        const double plunge = st.feed > 0 ? st.feed : (st.inches() ? 12 : 300);
        out << QStringLiteral("G1 Z%1 F%2").arg(num(st.pos[2]), num(plunge));
    } else if (st.posKnown[2] && st.pos[2] > safeZ) {
        out << QStringLiteral("G0 Z%1").arg(num(st.pos[2]));
    }
    if (st.feed > 0)
        out << QStringLiteral("F%1").arg(num(st.feed));
    if (st.feedMode != QLatin1String("G94") || st.distance != QLatin1String("G90"))
        out << QStringLiteral("%1 %2").arg(st.feedMode, st.distance);
    if (st.motion == QLatin1String("G0") || st.motion == QLatin1String("G1"))
        out << st.motion;
    return out;
}

bool continuesModalArc(const ModalState &state, const QByteArray &line)
{
    if (state.motion != QLatin1String("G2") && state.motion != QLatin1String("G3"))
        return false;
    const Words w = parseWords(QString::fromLatin1(line));
    const bool motionWord = w.hasG(0) || w.hasG(1) || w.hasG(2) || w.hasG(3);
    return w.anyAxis() && !motionWord;
}

bool hasMotionFrom(const GCodeJob &job, int from)
{
    for (int i = std::max(0, from); i < job.lines.size(); ++i) {
        const Words w = parseWords(QString::fromLatin1(job.lines.at(i).text));
        if (w.anyAxis() && !w.hasG(4) && !w.hasG(10) && !w.hasG(92))
            return true;
    }
    return false;
}
