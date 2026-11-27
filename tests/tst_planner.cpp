#include "jobplanner.h"
#include "probeprograms.h"
#include "settingsmodel.h"
#include "surfacing.h"

#include <QtTest>

namespace {

GCodeJob job(const QString &text)
{
    return prepareJob(text.split(QLatin1Char('\n')), QStringLiteral("t.nc"));
}

} // namespace

class TstPlanner : public QObject
{
    Q_OBJECT
private slots:
    void modalReport()
    {
        const ModalState m = parseModalReport(QStringLiteral("G1 G55 G18 G20 G91 G94 M3 M7 M8 T4 F800. S12000."));
        QCOMPARE(m.motion, QStringLiteral("G1"));
        QCOMPARE(m.wcs, QStringLiteral("G55"));
        QCOMPARE(m.plane, QStringLiteral("G18"));
        QCOMPARE(m.units, QStringLiteral("G20"));
        QCOMPARE(m.distance, QStringLiteral("G91"));
        QCOMPARE(m.spindle, QStringLiteral("M3"));
        QVERIFY(m.mist && m.flood);
        QCOMPARE(m.tool, 4);
        QCOMPARE(m.feed, 800.0);
        QCOMPARE(m.speed, 12000.0);
        const ModalState idle = parseModalReport(QStringLiteral("G0 G54 G17 G21 G90 G94 M5 M9 T0 F0 S0"));
        QVERIFY(!idle.spindleOn() && !idle.flood && !idle.mist);
    }

    void scanPositions()
    {
        const GCodeJob j = job(QStringLiteral("G21 G90\nG0 Z5\nG0 X10 Y20\nM3 S9000\nG1 Z-1 F300\nG91\nG1 X5\nG90\nG0 Z15\nG1 X1 Y1 Z-2 F500 (cut)"));
        ModalState s = scanModalState(j, 7); // through "G1 X5" (relative)
        QCOMPARE(s.pos[0], 15.0);
        QCOMPARE(s.pos[1], 20.0);
        QCOMPARE(s.pos[2], -1.0);
        QVERIFY(s.posKnown[0] && s.posKnown[1] && s.posKnown[2] && !s.posKnown[3]);
        QCOMPARE(s.distance, QStringLiteral("G91"));
        QCOMPARE(s.spindle, QStringLiteral("M3"));
        QCOMPARE(s.speed, 9000.0);
        QCOMPARE(s.feed, 300.0);
        QCOMPARE(s.maxZ, 5.0);
        s = scanModalState(j, j.lines.size());
        QCOMPARE(s.maxZ, 15.0);
        QCOMPARE(s.pos[2], -2.0);
        QCOMPARE(s.feed, 500.0);
    }

    void scanIgnoresNonMoves()
    {
        const GCodeJob j = job(QStringLiteral("G0 X1 Y2 Z3\nG10 L20 P0 X0\nG4 P1\nG92 X5\nG53 G0 Z-1\nG28"));
        const ModalState s = scanModalState(j, 4);
        QCOMPARE(s.pos[0], 1.0);
        QVERIFY(s.posKnown[2]);
        const ModalState after = scanModalState(j, 5); // G53 Z: work Z unknown
        QVERIFY(after.posKnown[0] && !after.posKnown[2]);
        const ModalState home = scanModalState(j, 6);
        QVERIFY(!home.posKnown[0] && !home.posKnown[1]);
    }

    void toolChanges()
    {
        const GCodeJob j = job(QStringLiteral("(T1 D=6 flat)\nT1 M6\nG0 X1 Y1\nM60\nT2\nM06 (change)\nG1 X2\nm6t3\nG1 X3"));
        const QVector<ToolChange> tc = findToolChanges(j);
        QCOMPARE(tc.size(), 3);
        QCOMPARE(tc.at(0).tool, 1);
        QVERIFY(tc.at(0).beforeMotion);
        QCOMPARE(tc.at(1).tool, 2);
        QVERIFY(!tc.at(1).beforeMotion);
        QCOMPARE(tc.at(2).tool, 3);
        QCOMPARE(removeM6("T1 M6"), QByteArray("T1"));
        QCOMPARE(removeM6("M06"), QByteArray());
        QCOMPARE(removeM6("M6T3"), QByteArray("T3"));
        QVERIFY(!hasM6("M60"));
        QVERIFY(!hasM6("M61 Q2"));
        QVERIFY(hasM6("G0 Z10 M6"));
    }

    void toolDescriptionsFromComments()
    {
        const QHash<int, QString> d = toolDescriptions({QStringLiteral("(T1 D=3.175 CR=0. - ZMIN=-5. - flat end mill)"),
                                                        QStringLiteral(";T2 - 60deg vbit"),
                                                        QStringLiteral("G0 X1 (T9 not a header)")});
        QCOMPARE(d.value(1), QStringLiteral("D=3.175 CR=0. - ZMIN=-5. - flat end mill"));
        QCOMPARE(d.value(2), QStringLiteral("60deg vbit"));
        QVERIFY(!d.contains(9));
    }

    void slice()
    {
        const GCodeJob j = job(QStringLiteral("G0 X0\n\nT2 M6\nG1 X1\nG1 X2"));
        const GCodeJob s = sliceJob(j, 1, 3, {QStringLiteral("G21 ; pre"), QStringLiteral("G0 Z5")}, true);
        QCOMPARE(s.lines.size(), 4);
        QCOMPARE(s.lines.at(0).text, QByteArray("G21"));
        QCOMPARE(s.lines.at(0).sourceLine, 1);
        QCOMPARE(s.lines.at(2).text, QByteArray("T2"));
        QCOMPARE(s.lines.at(2).sourceLine, 2);
        QCOMPARE(s.lines.at(3).sourceLine, 3);
        const GCodeJob only = sliceJob(job(QStringLiteral("M6\nG0 X1")), 0, 2, {}, true);
        QCOMPARE(only.lines.size(), 1);
    }

    void toolChangePreamble()
    {
        ToolChangeResume r;
        r.modal = parseModalReport(QStringLiteral("G1 G54 G17 G20 G90 G94 M3 M8 T2 F254 S10000"));
        r.wpos = {10, 20, 2, 0, 0, 0};
        r.safeMachineZ = -1;
        r.spindleDelaySec = 3;
        const QStringList p = toolChangeResumePreamble(r);
        QCOMPARE(p.at(0), QStringLiteral("G21 G90 G94 G54"));
        QCOMPARE(p.at(1), QStringLiteral("G53 G0 Z-1"));
        QCOMPARE(p.at(2), QStringLiteral("G0 X10 Y20"));
        QCOMPARE(p.at(3), QStringLiteral("M3 S10000"));
        QCOMPARE(p.at(4), QStringLiteral("G4 P3"));
        QCOMPARE(p.at(5), QStringLiteral("M8"));
        QCOMPARE(p.at(6), QStringLiteral("G1 Z2 F254"));
        QCOMPARE(p.at(7), QStringLiteral("F254"));
        QVERIFY(p.at(8).startsWith(QStringLiteral("G20 G90")));
        QCOMPARE(p.size(), 9); // motion was G1: already set by the plunge
    }

    void resumePreamble()
    {
        const GCodeJob j = job(QStringLiteral("G20 G90\nG0 Z0.5\nG0 X1 Y2\nS12000 M3\nG1 Z-0.1 F20\nG1 X3"));
        const ModalState s = scanModalState(j, 5);
        const QStringList p = resumeFromLinePreamble(s, s.maxZ, 2);
        QCOMPARE(p.at(0), QStringLiteral("G20 G90 G94")); // only what the file set: units, not G54 etc.
        QCOMPARE(p.at(1), QStringLiteral("G0 Z0.5"));
        QCOMPARE(p.at(2), QStringLiteral("G0 X1 Y2"));
        QCOMPARE(p.at(3), QStringLiteral("M3 S12000"));
        QCOMPARE(p.at(4), QStringLiteral("G4 P2"));
        QCOMPARE(p.at(5), QStringLiteral("G1 Z-0.1 F20"));
        QCOMPARE(p.at(6), QStringLiteral("F20"));
        QCOMPARE(p.last(), QStringLiteral("G1"));
    }

    void resumeKeepsMachineWcs()
    {
        // A file that selects G55 gets it back; one that never selects a WCS doesn't get G54 forced.
        const GCodeJob withWcs = job(QStringLiteral("G55 G17\nG0 X1 Y1 Z1\nG1 X2"));
        QVERIFY(resumeFromLinePreamble(scanModalState(withWcs, 2), 5, 0).at(0).startsWith(QStringLiteral("G55 G17")));
        const GCodeJob plain = job(QStringLiteral("G0 X1 Y1 Z1\nG1 X2 F100"));
        QCOMPARE(resumeFromLinePreamble(scanModalState(plain, 1), 5, 0).at(0), QStringLiteral("G90 G94"));
        const ModalState offs = scanModalState(job(QStringLiteral("G0 X1\nG92 X0\nG1 X2")), 2);
        QVERIFY(offs.offsetsChanged);
    }

    void arcsAndMotion()
    {
        const GCodeJob j = job(QStringLiteral("G0 X0 Y0\nG2 X10 Y0 I5 J0\nX0 Y0 I-5 J0\nG1 X5\nM5\nM30"));
        QVERIFY(continuesModalArc(scanModalState(j, 2), j.lines.at(2).text));
        QVERIFY(!continuesModalArc(scanModalState(j, 1), j.lines.at(1).text));
        QVERIFY(!continuesModalArc(scanModalState(j, 3), j.lines.at(3).text));
        QVERIFY(hasMotionFrom(j, 3));
        QVERIFY(!hasMotionFrom(j, 4));
    }

    void settingDefs()
    {
        const QStringList es = {
            QStringLiteral("[SETTING:0|35|Step pulse time|microseconds|6|#0.0|2.0||0|0]"),
            QStringLiteral("[SETTING:3|35|Step direction invert||4||||0|0]"),
            QStringLiteral("[SETTING:9|6|PWM spindle options||2|Enable,RPM controls spindle enable signal,Disable laser mode capability|||0|0]"),
            QStringLiteral("[SETTING:14|2|Invert control inputs||1|Reset,Feed hold,Cycle start|||1|0]"),
            QStringLiteral("[SETTING:39|1|Enable legacy RT commands||0||||0|0]"),
            QStringLiteral("[SETTING:341|9|Tool change mode||3|Normal,Manual touch off,Manual touch off @ G59.3|||0|0]"),
            QStringLiteral("garbage"),
        };
        QVector<SettingDef> d = SettingsModel::parseSettingDefs(es);
        QCOMPARE(d.size(), 6);
        QCOMPARE(d.at(0).type, SettingDef::Type::Decimal);
        QCOMPARE(d.at(0).min, QStringLiteral("2.0"));
        QCOMPARE(d.at(1).type, SettingDef::Type::AxisMask);
        QCOMPARE(d.at(2).type, SettingDef::Type::XBitfield);
        QCOMPARE(d.at(2).labels.size(), 3);
        QVERIFY(d.at(3).rebootRequired);
        QCOMPARE(d.at(5).labels.value(1), QStringLiteral("Manual touch off"));

        SettingsModel::applySettingHelp(d, {QStringLiteral("0\tStep pulse time\tmicroseconds\tfloat\t#0.0\tLine one.\\nLine two.\t2.0\t\t0\t0")});
        QCOMPARE(d.at(0).description, QStringLiteral("Line one.\nLine two."));

        const QVector<SettingGroup> g = SettingsModel::parseSettingGroups({QStringLiteral("[SETTINGGROUP:9|0|Tool change]")});
        QCOMPARE(g.size(), 1);
        QCOMPARE(g.at(0).name, QStringLiteral("Tool change"));

        QCOMPARE(SettingsModel::validate(d.at(0), QStringLiteral("1.5")), QStringLiteral("Minimum is 2.0"));
        QVERIFY(SettingsModel::validate(d.at(0), QStringLiteral("2.5")).isEmpty());
        QVERIFY(!SettingsModel::validate(d.at(1), QStringLiteral("1.5")).isEmpty());
        QVERIFY(!SettingsModel::validate(d.at(0), QStringLiteral("abc")).isEmpty());
    }

    void fallback()
    {
        const QVector<SettingDef> d = SettingsModel::fallbackDefs({100, 3, 20, 10, 999}, QStringLiteral("XYZ"));
        QCOMPARE(d.size(), 5);
        QCOMPARE(d.at(0).id, 3);
        QCOMPARE(d.at(0).type, SettingDef::Type::AxisMask);
        QCOMPARE(d.at(0).labels, QStringList({"X", "Y", "Z"}));
        QCOMPARE(d.at(1).type, SettingDef::Type::Bitfield);
        QCOMPARE(d.at(2).type, SettingDef::Type::Bool);
        QVERIFY(d.at(3).name.contains(QStringLiteral("steps")));
        QCOMPARE(d.at(4).name, QStringLiteral("$999"));
        QVERIFY(SettingsModel::sameValue(QStringLiteral("10.000"), QStringLiteral("10")));
        QVERIFY(!SettingsModel::sameValue(QStringLiteral("10.5"), QStringLiteral("10")));
    }

    void probeZ()
    {
        ProbePrograms::Params p; // XYZ Probe Plus
        p.mode = ProbePrograms::Mode::Z;
        QCOMPARE(ProbePrograms::program(p),
                 QStringList({"G21 G90 G94", "G10 P0 L20 Z0", "G38.2 Z-25 F100", "G4 P0.4", "G10 P0 L20 Z9", "$J=G91G21Z5F1000"}));
        QCOMPARE(ProbePrograms::zPlate(20).at(4), QStringLiteral("G10 P0 L20 Z20"));
    }

    void probeXyzCorner()
    {
        ProbePrograms::Params p;
        p.bitDiameter = 6.35;
        const QStringList fl = ProbePrograms::program(p);
        QCOMPARE(fl.size(), 22);
        QCOMPARE(fl.at(2), QStringLiteral("G0 X22.5 Y22.5"));
        QCOMPARE(fl.at(5), QStringLiteral("G10 P0 L20 Z9"));
        QCOMPARE(fl.at(6), QStringLiteral("G0 Z14"));
        QCOMPARE(fl.at(8), QStringLiteral("G0 Z3"));
        QCOMPARE(fl.at(11), QStringLiteral("G10 P0 L20 X-13.175"));
        QCOMPARE(fl.at(12), QStringLiteral("G0 X-15.175"));
        QCOMPARE(fl.at(18), QStringLiteral("G10 P0 L20 Y-13.175"));
        QCOMPARE(fl.last(), QStringLiteral("G0 X0 Y0"));

        p.corner = ProbePrograms::Corner::Centre;
        p.stockWidth = 200;
        p.stockLength = 100;
        const QStringList c = ProbePrograms::program(p);
        QCOMPARE(c.size(), 25);
        QCOMPARE(c.at(22), QStringLiteral("G10 P0 L20 X-100"));
        QCOMPARE(c.at(23), QStringLiteral("G10 P0 L20 Y-50"));
    }

    void probeAuto()
    {
        const QStringList start = ProbePrograms::autoStart({10, 10, 9});
        QCOMPARE(start.at(11), QStringLiteral("G10 P0 L20 X-10")); // no bit radius in auto mode
        QCOMPARE(start.last(), QStringLiteral("G38.2 X10 F50"));
        ProbePrograms::AutoState st;
        // A 12 mm hole centred on machine X=-100, Y=-50 probed with a 6 mm bit:
        // walls touched at centre +/- 3.
        QCOMPARE(ProbePrograms::autoNext(st, -97, 0).last(), QStringLiteral("G38.2 X-10 F50"));
        QCOMPARE(ProbePrograms::autoNext(st, -103, 0).at(2), QStringLiteral("G0 X3"));
        ProbePrograms::autoNext(st, 0, -47);
        QCOMPARE(ProbePrograms::autoNext(st, 0, -53).at(2), QStringLiteral("G0 Y3"));
        ProbePrograms::autoNext(st, -103, 0);
        QVERIFY(!st.done);
        const QStringList last = ProbePrograms::autoNext(st, -97, 0);
        QVERIFY(st.done);
        QCOMPARE(last.at(2), QStringLiteral("G0 X-3"));
        QCOMPARE(last.at(4), QStringLiteral("G10 P0 L20 X0 Y0"));
        QCOMPARE(st.bitDiameter(), 6.0);
    }

    void surfacing()
    {
        Surfacing::Params p;
        p.toolDiameter = 20;
        p.stepoverPct = 50;
        p.width = 100;
        p.length = 55;
        p.depthPerPass = 1.5;
        p.finalDepth = 3;
        p.framing = false;
        const QStringList g = Surfacing::generate(p);
        QVERIFY(g.contains("M3 S1000; Spindle On"));
        QVERIFY(g.contains("M8 ;  Coolant On"));
        QCOMPARE(g.filter("; Plunge").size(), 2);
        QVERIFY(g.contains("G1 X10 Y10 Z-1.5; Plunge"));
        QVERIFY(g.contains("G1 X10 Y10 Z-3; Plunge"));
        // Rows at Y10, 20, 30, 40 and the far edge 45, alternating direction.
        QVERIFY(g.contains("G1 X90 Y40 Z-3"));
        QVERIFY(g.contains("G1 Y45"));
        QCOMPARE(g.filter("G1 Y").size(), 10);
        QCOMPARE(g.last(), QStringLiteral("M9 ;  Coolant Off"));

        // A final depth smaller than the depth per pass is one pass at the final depth.
        p.depthPerPass = 3;
        p.finalDepth = 1;
        const QStringList one = Surfacing::generate(p);
        QCOMPARE(one.filter("; Plunge").size(), 1);
        QVERIFY(one.contains("G1 X10 Y10 Z-1; Plunge"));
        p.alongX = false;
        p.framing = true;
        const QStringList y = Surfacing::generate(p);
        QVERIFY(y.contains("G1 Y10 X10 Z-1; Plunge"));
        QVERIFY(y.contains("; Framing pass"));
    }

    void macroShortcuts();
};

#include "macros.h"
void TstPlanner::macroShortcuts()
{
    QCOMPARE(MacroFormat::parseShortcut("ctrl+shift+f"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F));
    QCOMPARE(MacroFormat::parseShortcut("alt+up"), QKeySequence(Qt::ALT | Qt::Key_Up));
    QCOMPARE(MacroFormat::parseShortcut("+"), QKeySequence(Qt::Key_Plus));
    QCOMPARE(MacroFormat::parseShortcut("ctrl++"), QKeySequence(Qt::CTRL | Qt::Key_Plus));
    QCOMPARE(MacroFormat::parseShortcut("f2"), QKeySequence(Qt::Key_F2));
    QCOMPARE(MacroFormat::formatShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F)), QStringLiteral("ctrl+shift+f"));
    QCOMPARE(MacroFormat::formatShortcut(QKeySequence(Qt::ALT | Qt::Key_Space)), QStringLiteral("alt+space"));
    const QJsonObject o{{"title", "Park"}, {"gcode", "G53 G0 Z-5"}, {"class", "success"}, {"macrokeyboardshortcut", "ctrl+p"}};
    const Macro m = Macro::fromJson(o);
    QVERIFY(m.isGcode());
    QCOMPARE(m.shortcut, QKeySequence(Qt::CTRL | Qt::Key_P));
    QCOMPARE(m.toJson().value("macrokeyboardshortcut").toString(), QStringLiteral("ctrl+p"));
    QCOMPARE(m.toJson().value("codetype").toString(), QStringLiteral("gcode"));
}

QTEST_GUILESS_MAIN(TstPlanner)
#include "tst_planner.moc"
