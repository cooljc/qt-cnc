#include "gcodejob.h"
#include "gcodeparser.h"
#include "grblstrings.h"
#include "statusreport.h"

#include <QtTest>

class TstParsers : public QObject
{
    Q_OBJECT
private slots:
    void statusGrblHal();
    void statusGrblWPos();
    void statusHoldSubstate();
    void statusRejectsGarbage();
    void stripComments_data();
    void stripComments();
    void prepareJobMapsLines();
    void fitToBuffer();
    void linearMoves();
    void relativeAndInches();
    void arcIJKQuarter();
    void arcRadiusMatchesIJK();
    void arcFullCircle();
    void arcZXPlane();
    void unsupportedSkipped();
    void strings();
};

void TstParsers::statusGrblHal()
{
    auto r = parseStatusReport(QStringLiteral("<Run|MPos:0.400,-1.250,3.000|Bf:99,1023|FS:222,12000|WCO:1.000,2.000,3.000|Ov:110,50,90|A:SF|Pn:XP|Ln:42>"));
    QVERIFY(r);
    QCOMPARE(r->state, QStringLiteral("Run"));
    QCOMPARE(r->axisCount, 3);
    QVERIFY(r->hasMPos);
    QVERIFY(!r->hasWPos);
    QCOMPARE(r->mpos[0], 0.4);
    QCOMPARE(r->mpos[1], -1.25);
    QVERIFY(r->hasWco);
    QCOMPARE(r->wco[2], 3.0);
    QCOMPARE(r->feed, 222.0);
    QCOMPARE(r->spindle, 12000.0);
    QCOMPARE(r->plannerFree, 99);
    QCOMPARE(r->rxFree, 1023);
    QCOMPARE(r->feedOverride, 110);
    QCOMPARE(r->rapidOverride, 50);
    QCOMPARE(r->spindleOverride, 90);
    QCOMPARE(r->accessories, QStringLiteral("SF"));
    QCOMPARE(r->pins, QStringLiteral("XP"));
    QCOMPARE(r->lineNumber, 42);
}

void TstParsers::statusGrblWPos()
{
    auto r = parseStatusReport(QStringLiteral("<Idle|WPos:1.000,2.000,3.000,45.000|F:500>"));
    QVERIFY(r);
    QVERIFY(r->hasWPos);
    QCOMPARE(r->axisCount, 4);
    QCOMPARE(r->wpos[3], 45.0);
    QVERIFY(r->hasFeed);
    QCOMPARE(r->feed, 500.0);
    QVERIFY(!r->hasOverrides);
    QVERIFY(!r->hasAccessories);
}

void TstParsers::statusHoldSubstate()
{
    auto r = parseStatusReport(QStringLiteral("<Hold:0|MPos:0,0,0>"));
    QVERIFY(r);
    QCOMPARE(r->state, QStringLiteral("Hold"));
    QCOMPARE(r->subState, 0);
    // Ov present without A: means accessories are all off.
    auto r2 = parseStatusReport(QStringLiteral("<Idle|MPos:0,0,0|Ov:100,100,100>"));
    QVERIFY(r2->hasAccessories);
    QVERIFY(r2->accessories.isEmpty());
}

void TstParsers::statusRejectsGarbage()
{
    QVERIFY(!parseStatusReport(QStringLiteral("ok")));
    QVERIFY(!parseStatusReport(QStringLiteral("<Idle|MPos:0,0,0")));
    QVERIFY(!parseStatusReport(QStringLiteral("<>")));
}

void TstParsers::stripComments_data()
{
    QTest::addColumn<QString>("in");
    QTest::addColumn<QString>("out");
    QTest::newRow("plain") << "G1 X1" << "G1 X1";
    QTest::newRow("semicolon") << "G1 X1 ; move" << "G1 X1";
    QTest::newRow("paren") << "G1 (move) X1" << "G1  X1";
    QTest::newRow("only comment") << "(header)" << "";
    QTest::newRow("percent") << "%" << "";
    QTest::newRow("whitespace") << "   \t" << "";
}

void TstParsers::stripComments()
{
    QFETCH(QString, in);
    QFETCH(QString, out);
    QCOMPARE(stripGCodeComments(in), out);
}

void TstParsers::prepareJobMapsLines()
{
    const QStringList src = {"(header)", "G21", "", "G0 X1 ; rapid", "%", "G1 X2 F100"};
    const GCodeJob job = prepareJob(src, "t.nc");
    QCOMPARE(job.lines.size(), 3);
    QCOMPARE(job.lines[0].text, QByteArray("G21"));
    QCOMPARE(job.lines[0].sourceLine, 1);
    QCOMPARE(job.lines[1].text, QByteArray("G0 X1"));
    QCOMPARE(job.lines[1].sourceLine, 3);
    QCOMPARE(job.lines[2].sourceLine, 5);
    QCOMPARE(job.sourceLineCount, 6);
}

void TstParsers::fitToBuffer()
{
    GCodeJob job = prepareJob({"G1 X1.0000 Y2.0000 Z3.0000 F100", "G1 X1"});
    // 31 chars with spaces, 27 without; buffer 30 allows 28.
    const QVector<int> bad = fitJobToBuffer(job, 30);
    QVERIFY(bad.isEmpty());
    QCOMPARE(job.lines[0].text, QByteArray("G1X1.0000Y2.0000Z3.0000F100"));
    QCOMPARE(job.lines[1].text, QByteArray("G1 X1"));
    GCodeJob job2 = prepareJob({"G1 X1.0000 Y2.0000 Z3.0000 F100"});
    QCOMPARE(fitJobToBuffer(job2, 20).size(), 1);
}

void TstParsers::linearMoves()
{
    const Toolpath tp = parseToolpath({"G21 G90", "G0 X10 Y5", "G1 Z-1 F100", "X20"});
    QCOMPARE(tp.segmentCount(), 3);
    QVERIFY(!tp.empty);
    QCOMPARE(tp.min, QVector3D(0, 0, -1));
    QCOMPARE(tp.max, QVector3D(20, 5, 0));
    QCOMPARE(tp.vertices[3], float(Toolpath::Rapid));
    QCOMPARE(tp.vertices[4], 1.0f);      // source line of first segment
    QCOMPARE(tp.vertices[10 + 3], float(Toolpath::Feed));
    QCOMPARE(tp.vertices[20 + 4], 3.0f); // "X20" is modal G1 on line 3
    QCOMPARE(tp.vertices[20 + 5], 20.0f);
    QVERIFY(qFuzzyCompare(tp.rapidLength, std::hypot(10.0, 5.0)));
    QVERIFY(qFuzzyCompare(tp.feedLength, 11.0));
}

void TstParsers::relativeAndInches()
{
    const Toolpath tp = parseToolpath({"G20 G91", "G1 X1 F10", "X1", "G21 G90 G1 X0"});
    QCOMPARE(tp.max.x(), 50.8f);
    QCOMPARE(tp.segmentCount(), 3);
    const int last = (tp.segmentCount() - 1) * 10;
    QCOMPARE(tp.vertices[last + 5], 0.0f);
}

void TstParsers::arcIJKQuarter()
{
    // CCW quarter circle radius 10 around origin from (10,0) to (0,10).
    const Toolpath tp = parseToolpath({"G0 X10 Y0", "G3 X0 Y10 I-10 J0 F100"});
    QVERIFY(tp.segmentCount() > 10);
    for (int i = 1; i < tp.segmentCount(); ++i) {
        const float *v = tp.vertices.constData() + i * 10;
        QVERIFY(std::fabs(std::hypot(v[0], v[1]) - 10.0) < 0.02);
        QVERIFY(v[0] >= -1e-3 && v[1] >= -1e-3); // stays in first quadrant
    }
    QVERIFY(std::fabs(tp.feedLength - 10.0 * M_PI / 2) < 0.01);
}

void TstParsers::arcRadiusMatchesIJK()
{
    const Toolpath a = parseToolpath({"G0 X10 Y0", "G2 X0 Y-10 I-10 J0 F100"});
    const Toolpath b = parseToolpath({"G0 X10 Y0", "G2 X0 Y-10 R10 F100"});
    QVERIFY(std::fabs(a.feedLength - b.feedLength) < 1e-6);
    QVERIFY(std::fabs(a.min.y() - (-10)) < 1e-3);
    QVERIFY(a.max.y() < 1e-3); // CW from (10,0) to (0,-10) goes through 4th quadrant
}

void TstParsers::arcFullCircle()
{
    const Toolpath tp = parseToolpath({"G0 X5 Y0", "G2 X5 Y0 I-5 J0 F100"});
    QVERIFY(std::fabs(tp.feedLength - 2 * M_PI * 5) < 0.02);
    QVERIFY(std::fabs(tp.min.x() + 5) < 0.01);
}

void TstParsers::arcZXPlane()
{
    // G18: arc in the ZX plane, Y unchanged. Viewed from +Y, going from +X
    // to +Z is clockwise, so G2 is the quarter arc and G3 the long way round.
    const Toolpath tp = parseToolpath({"G18", "G0 X10 Z0", "G2 X0 Z10 I-10 K0 F100"});
    QVERIFY(std::fabs(tp.max.z() - 10) < 1e-3);
    QCOMPARE(tp.max.y(), 0.0f);
    QVERIFY(std::fabs(tp.feedLength - 10.0 * M_PI / 2) < 0.01);
    const Toolpath ccw = parseToolpath({"G18", "G0 X10 Z0", "G3 X0 Z10 I-10 K0 F100"});
    QVERIFY(std::fabs(ccw.feedLength - 10.0 * M_PI * 1.5) < 0.02);
    QVERIFY(std::fabs(ccw.min.x() + 10) < 0.01);
}

void TstParsers::unsupportedSkipped()
{
    const Toolpath tp = parseToolpath({"G53 G0 Z-5", "G0 X1", "$H", "G4 P1", "G10 L20 P0 X0"});
    QCOMPARE(tp.segmentCount(), 1);
    QVERIFY(!tp.warnings.isEmpty());
}

void TstParsers::strings()
{
    QVERIFY(GrblStrings::error(9).contains(QStringLiteral("locked out")));
    QVERIFY(GrblStrings::alarm(1).contains(QStringLiteral("limit"), Qt::CaseInsensitive));
    QCOMPARE(GrblStrings::error(9999), QStringLiteral("Unknown error"));
}

QTEST_GUILESS_MAIN(TstParsers)
#include "tst_parsers.moc"
