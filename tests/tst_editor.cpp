// G-code editor panel: text round trip, change tracking, saving, find and
// replace, selected lines and read-only mode. Runs on the offscreen platform.

#include "gcodeeditor.h"

#include <QAction>
#include <QApplication>
#include <QLineEdit>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QToolButton>
#include <QtTest>

class TstEditor : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void roundTrip();
    void editsAreTrackedAndApplied();
    void livePreviewDebounced();
    void saveWritesFile();
    void selectedLines();
    void replaceAll();
    void readOnlyWhileRunning();
    void highlighterFlagsBadWords();

private:
    QTemporaryDir m_cfg;
};

void TstEditor::initTestCase()
{
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_cfg.path()); // don't touch real settings
}

void TstEditor::roundTrip()
{
    GCodeEditorPanel p;
    const QStringList lines = {QStringLiteral("G21 G90"), QStringLiteral("(comment)"), QStringLiteral("G1 X10 F500"), QString()};
    p.setContent(QStringLiteral("a.nc"), QStringLiteral("/tmp/a.nc"), lines);
    QCOMPARE(p.lines(), lines);
    QCOMPARE(p.name(), QStringLiteral("a.nc"));
    QVERIFY(!p.isModified());
    QVERIFY(!p.hasUnappliedChanges());
}

void TstEditor::editsAreTrackedAndApplied()
{
    GCodeEditorPanel p;
    p.setContent(QStringLiteral("a.nc"), QString(), {QStringLiteral("G0 X0")});
    QSignalSpy mod(&p, &GCodeEditorPanel::modificationChanged);
    QVERIFY(!p.applyAction()->isEnabled());
    p.editor()->moveCursor(QTextCursor::End);
    p.editor()->insertPlainText(QStringLiteral("\nG1 X5 F100"));
    QVERIFY(p.isModified());
    QVERIFY(p.hasUnappliedChanges());
    QVERIFY(p.applyAction()->isEnabled());
    QCOMPARE(mod.count(), 1);
    QSignalSpy apply(&p, &GCodeEditorPanel::applyRequested);
    p.applyAction()->trigger();
    QCOMPARE(apply.count(), 1);
    p.markApplied();
    QVERIFY(!p.hasUnappliedChanges());
    QVERIFY(p.isModified()); // still not saved
    QCOMPARE(p.lines().last(), QStringLiteral("G1 X5 F100"));
}

void TstEditor::livePreviewDebounced()
{
    GCodeEditorPanel p;
    p.setContent(QStringLiteral("a.nc"), QString(), {QStringLiteral("G0 X0")});
    QSignalSpy apply(&p, &GCodeEditorPanel::applyRequested);
    for (const char c : QByteArray(" Y1 Z2"))
        p.editor()->insertPlainText(QString(QLatin1Char(c)));
    QCOMPARE(apply.count(), 0); // not on every keystroke
    QTRY_COMPARE_WITH_TIMEOUT(apply.count(), 1, 3000);
    QTest::qWait(800);
    QCOMPARE(apply.count(), 1);

    // Not while read-only.
    apply.clear();
    p.setEditable(false);
    p.setEditable(true);
    QTest::qWait(800);
    QCOMPARE(apply.count(), 0);
}

void TstEditor::saveWritesFile()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("job.nc"));
    GCodeEditorPanel p;
    p.setContent(QStringLiteral("job.nc"), path, {QStringLiteral("G0 X0"), QString()});
    p.editor()->moveCursor(QTextCursor::Start);
    p.editor()->insertPlainText(QStringLiteral("G21\n"));
    QSignalSpy saved(&p, &GCodeEditorPanel::saved);
    QVERIFY(p.save());
    QCOMPARE(saved.count(), 1);
    QVERIFY(!p.isModified());
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), QByteArray("G21\nG0 X0\n"));
    QVERIFY(p.maybeSave(QString())); // nothing to ask
}

void TstEditor::selectedLines()
{
    GCodeEditorPanel p;
    p.setContent(QStringLiteral("a.nc"), QString(), {QStringLiteral("L0"), QStringLiteral("L1"), QStringLiteral("L2"), QStringLiteral("L3")});
    QSignalSpy spy(&p, &GCodeEditorPanel::selectedLinesChanged);
    p.editor()->goToLine(2);
    QCOMPARE(p.selectedLines(), std::make_pair(2, 2));
    QVERIFY(!spy.isEmpty());
    QCOMPARE(spy.last().at(0).toInt(), 2);

    // Selecting lines 1-2 by dragging to the start of line 3 excludes line 3.
    QTextCursor c(p.editor()->document()->findBlockByNumber(1));
    c.setPosition(p.editor()->document()->findBlockByNumber(3).position(), QTextCursor::KeepAnchor);
    p.editor()->setTextCursor(c);
    QCOMPARE(p.selectedLines(), std::make_pair(1, 2));
}

void TstEditor::replaceAll()
{
    GCodeEditorPanel p;
    p.setContent(QStringLiteral("a.nc"), QString(), {QStringLiteral("G1 X1 F500"), QStringLiteral("G1 Y1 f500"), QStringLiteral("G0 Z5")});
    auto edits = p.findChildren<QLineEdit *>();
    QCOMPARE(edits.size(), 2);
    QLineEdit *find = edits.at(0)->placeholderText() == QLatin1String("Find") ? edits.at(0) : edits.at(1);
    QLineEdit *repl = find == edits.at(0) ? edits.at(1) : edits.at(0);
    find->setText(QStringLiteral("F500"));
    repl->setText(QStringLiteral("F800"));
    // replaceAll is private; trigger it through its button.
    for (QToolButton *b : p.findChildren<QToolButton *>()) {
        if (b->text() == QLatin1String("All"))
            b->click();
    }
    QCOMPARE(p.lines(), (QStringList{QStringLiteral("G1 X1 F800"), QStringLiteral("G1 Y1 F800"), QStringLiteral("G0 Z5")}));
    QVERIFY(p.hasUnappliedChanges());
    p.editor()->undo(); // one undo step
    QCOMPARE(p.lines().at(1), QStringLiteral("G1 Y1 f500"));
}

void TstEditor::readOnlyWhileRunning()
{
    GCodeEditorPanel p;
    p.setContent(QStringLiteral("a.nc"), QString(), {QStringLiteral("G0 X0"), QStringLiteral("G0 X1")});
    p.setEditable(false);
    QVERIFY(p.editor()->isReadOnly());
    QVERIFY(!p.newAction()->isEnabled());
    p.setRunningLine(1);
    QTRY_VERIFY(!p.editor()->extraSelections().isEmpty());
    QCOMPARE(p.editor()->extraSelections().last().cursor.blockNumber(), 1);
    p.setEditable(true);
    QVERIFY(!p.editor()->isReadOnly());
    // The running line is cleared again.
    for (const auto &s : p.editor()->extraSelections())
        QVERIFY(s.format.background().color().green() != 163);
}

void TstEditor::highlighterFlagsBadWords()
{
    QTextDocument doc;
    GCodeHighlighter h(&doc);
    doc.setPlainText(QStringLiteral("G1 X10 ? (ok) ; tail\n$H\nG1 X"));
    h.rehighlight(); // normally deferred to the event loop
    auto formats = [&](int block) { return doc.findBlockByNumber(block).layout()->formats(); };
    auto underlinedAt = [&](int block, int pos) {
        for (const QTextLayout::FormatRange &r : formats(block)) {
            if (pos >= r.start && pos < r.start + r.length)
                return r.format.underlineStyle() == QTextCharFormat::WaveUnderline;
        }
        return false;
    };
    QVERIFY(!underlinedAt(0, 0)); // G1
    QVERIFY(underlinedAt(0, 7));  // ?
    QVERIFY(!underlinedAt(0, 10)); // comment
    QVERIFY(!underlinedAt(1, 0)); // $H
    QVERIFY(underlinedAt(2, 3));  // X without a value
}

QTEST_MAIN(TstEditor)
#include "tst_editor.moc"
