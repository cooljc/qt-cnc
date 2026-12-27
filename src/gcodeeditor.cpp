#include "gcodeeditor.h"

#include <QAction>
#include <QCheckBox>
#include <QContextMenuEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QSaveFile>
#include <QScrollBar>
#include <QSettings>
#include <QStyle>
#include <QTextBlock>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

// ---------------------------------------------------------------------------
// Highlighter
// ---------------------------------------------------------------------------

GCodeHighlighter::GCodeHighlighter(QTextDocument *doc)
    : QSyntaxHighlighter(doc)
{
    const bool dark = QPalette().color(QPalette::Base).lightness() < 128;
    auto fmt = [](const char *color, bool bold = false, bool italic = false) {
        QTextCharFormat f;
        f.setForeground(QColor(QLatin1String(color)));
        if (bold)
            f.setFontWeight(QFont::Bold);
        f.setFontItalic(italic);
        return f;
    };
    m_g = fmt(dark ? "#60a5fa" : "#1d4ed8", true);
    m_m = fmt(dark ? "#c084fc" : "#7e22ce", true);
    m_axis = fmt(dark ? "#34d399" : "#047857");
    m_arc = fmt(dark ? "#5eead4" : "#0f766e");
    m_feed = fmt(dark ? "#fb923c" : "#c2410c");
    m_tool = fmt(dark ? "#f87171" : "#b91c1c", true);
    m_lineNo = fmt(dark ? "#64748b" : "#94a3b8");
    m_param = fmt(dark ? "#facc15" : "#a16207");
    m_comment = fmt(dark ? "#94a3b8" : "#64748b", false, true);
    m_system = fmt(dark ? "#fbbf24" : "#92400e", true);
    m_error.setUnderlineStyle(QTextCharFormat::WaveUnderline);
    m_error.setUnderlineColor(QColor(QStringLiteral("#ef4444")));
    m_error.setForeground(QColor(QStringLiteral("#ef4444")));
}

void GCodeHighlighter::highlightBlock(const QString &text)
{
    const int n = int(text.size());
    bool first = true; // nothing but whitespace so far
    int i = 0;
    while (i < n) {
        const QChar c = text.at(i);
        if (c.isSpace()) {
            ++i;
            continue;
        }
        if (c == QLatin1Char('(')) {
            const int close = int(text.indexOf(QLatin1Char(')'), i));
            const int end = close < 0 ? n : close + 1;
            setFormat(i, end - i, close < 0 ? m_error : m_comment);
            i = end;
            continue;
        }
        if (c == QLatin1Char(';')) {
            setFormat(i, n - i, m_comment);
            break;
        }
        if (c == QLatin1Char('%')) {
            setFormat(i, 1, m_comment);
            ++i;
            continue;
        }
        if (first && c == QLatin1Char('$')) { // Grbl system command
            setFormat(i, n - i, m_system);
            break;
        }
        first = false;
        if (c == QLatin1Char('[')) { // grblHAL expression
            const int close = int(text.indexOf(QLatin1Char(']'), i));
            const int end = close < 0 ? n : close + 1;
            setFormat(i, end - i, close < 0 ? m_error : m_param);
            i = end;
            continue;
        }
        if (c == QLatin1Char('#')) { // parameter reference
            int j = i + 1;
            while (j < n && (text.at(j).isDigit() || text.at(j) == QLatin1Char('<') || text.at(j) == QLatin1Char('>')
                             || text.at(j).isLetter() || text.at(j) == QLatin1Char('_')))
                ++j;
            setFormat(i, j - i, m_param);
            i = j;
            continue;
        }
        if (c.isLetter() && c.unicode() < 128) {
            // A word: letter, optional spaces, then a number or an expression.
            int j = i + 1;
            while (j < n && (text.at(j) == QLatin1Char(' ') || text.at(j) == QLatin1Char('\t')))
                ++j;
            const int numStart = j;
            bool hasValue = false;
            if (j < n && (text.at(j) == QLatin1Char('#') || text.at(j) == QLatin1Char('['))) {
                hasValue = true; // value from a parameter or expression, coloured on the next pass
            } else {
                if (j < n && (text.at(j) == QLatin1Char('+') || text.at(j) == QLatin1Char('-')))
                    ++j;
                while (j < n && (text.at(j).isDigit() || text.at(j) == QLatin1Char('.'))) {
                    hasValue = true;
                    ++j;
                }
            }
            if (!hasValue) {
                setFormat(i, 1, m_error);
                ++i;
                continue;
            }
            const int end = text.at(numStart) == QLatin1Char('#') || text.at(numStart) == QLatin1Char('[') ? i + 1 : j;
            const QTextCharFormat *f = &m_param;
            switch (c.toUpper().toLatin1()) {
            case 'G': f = &m_g; break;
            case 'M': f = &m_m; break;
            case 'X': case 'Y': case 'Z': case 'A': case 'B': case 'C': case 'U': case 'V': case 'W': f = &m_axis; break;
            case 'I': case 'J': case 'K': case 'R': f = &m_arc; break;
            case 'F': case 'S': f = &m_feed; break;
            case 'T': f = &m_tool; break;
            case 'N': f = &m_lineNo; break;
            default: break;
            }
            setFormat(i, end - i, *f);
            i = end;
            continue;
        }
        if (QStringLiteral("=+-*/").contains(c)) { // assignments and arithmetic (grblHAL)
            setFormat(i, 1, m_param);
            ++i;
            continue;
        }
        if (c.isDigit() || c == QLatin1Char('.')) { // a bare number, e.g. after '='
            int j = i;
            while (j < n && (text.at(j).isDigit() || text.at(j) == QLatin1Char('.')))
                ++j;
            setFormat(i, j - i, m_param);
            i = j;
            continue;
        }
        setFormat(i, 1, m_error);
        ++i;
    }
}

// ---------------------------------------------------------------------------
// Editor
// ---------------------------------------------------------------------------

namespace {

class LineNumberArea : public QWidget
{
public:
    explicit LineNumberArea(GCodeEditor *editor)
        : QWidget(editor)
        , m_editor(editor)
    {
    }
    QSize sizeHint() const override { return QSize(m_editor->lineNumberAreaWidth(), 0); }

protected:
    void paintEvent(QPaintEvent *e) override { m_editor->paintLineNumbers(e); }
    void mousePressEvent(QMouseEvent *e) override
    {
        // Click a line number to select the line.
        const QTextCursor c = m_editor->cursorForPosition(QPoint(0, e->position().toPoint().y()));
        QTextCursor sel(c.block());
        sel.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        m_editor->setTextCursor(sel);
        m_editor->setFocus();
    }

private:
    GCodeEditor *m_editor;
};

} // namespace

GCodeEditor::GCodeEditor(QWidget *parent)
    : QPlainTextEdit(parent)
    , m_lineArea(new LineNumberArea(this))
    , m_runningTimer(new QTimer(this))
{
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setTabChangesFocus(false);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    setFont(mono);
    m_runningTimer->setSingleShot(true);
    m_runningTimer->setInterval(100);
    connect(m_runningTimer, &QTimer::timeout, this, &GCodeEditor::showRunningLine);

    connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { setViewportMargins(lineNumberAreaWidth(), 0, 0, 0); });
    connect(this, &QPlainTextEdit::updateRequest, this, &GCodeEditor::updateLineNumberArea);
    auto selChanged = [this] {
        updateExtraSelections();
        const auto sel = selectedLines();
        if (sel != m_lastSelection) {
            m_lastSelection = sel;
            emit selectedLinesChanged(sel.first, sel.second);
        }
    };
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, selChanged);
    connect(this, &QPlainTextEdit::selectionChanged, this, selChanged);
    setViewportMargins(lineNumberAreaWidth(), 0, 0, 0);
    updateExtraSelections();
}

int GCodeEditor::lineNumberAreaWidth() const
{
    int digits = 1;
    for (int max = std::max(1, blockCount()); max >= 10; max /= 10)
        ++digits;
    return 12 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * std::max(3, digits);
}

void GCodeEditor::updateLineNumberArea(const QRect &rect, int dy)
{
    if (dy)
        m_lineArea->scroll(0, dy);
    else
        m_lineArea->update(0, rect.y(), m_lineArea->width(), rect.height());
}

void GCodeEditor::resizeEvent(QResizeEvent *e)
{
    QPlainTextEdit::resizeEvent(e);
    const QRect cr = contentsRect();
    m_lineArea->setGeometry(QRect(cr.left(), cr.top(), lineNumberAreaWidth(), cr.height()));
}

void GCodeEditor::paintLineNumbers(QPaintEvent *e)
{
    QPainter p(m_lineArea);
    const QPalette pal = palette();
    p.fillRect(e->rect(), pal.color(QPalette::AlternateBase));
    const int current = textCursor().blockNumber();
    QTextBlock block = firstVisibleBlock();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + qRound(blockBoundingRect(block).height());
    const int w = m_lineArea->width() - 6;
    while (block.isValid() && top <= e->rect().bottom()) {
        if (block.isVisible() && bottom >= e->rect().top()) {
            const int n = block.blockNumber();
            QColor c = pal.color(QPalette::PlaceholderText);
            if (n == m_shownRunningLine)
                c = QColor(QStringLiteral("#16a34a"));
            else if (n == current)
                c = pal.color(QPalette::Text);
            p.setPen(c);
            p.drawText(0, top, w, fontMetrics().height(), Qt::AlignRight, QString::number(n + 1));
        }
        block = block.next();
        top = bottom;
        bottom = top + qRound(blockBoundingRect(block).height());
    }
}

void GCodeEditor::updateExtraSelections()
{
    QList<QTextEdit::ExtraSelection> sels;
    const bool dark = palette().color(QPalette::Base).lightness() < 128;
    if (!isReadOnly()) {
        QTextEdit::ExtraSelection s;
        s.format.setBackground(dark ? QColor(255, 255, 255, 14) : QColor(0, 0, 0, 12));
        s.format.setProperty(QTextFormat::FullWidthSelection, true);
        s.cursor = textCursor();
        s.cursor.clearSelection();
        sels.append(s);
    }
    if (m_shownRunningLine >= 0) {
        const QTextBlock b = document()->findBlockByNumber(m_shownRunningLine);
        if (b.isValid()) {
            QTextEdit::ExtraSelection s;
            s.format.setBackground(dark ? QColor(22, 163, 74, 70) : QColor(22, 163, 74, 50));
            s.format.setProperty(QTextFormat::FullWidthSelection, true);
            s.cursor = QTextCursor(b);
            sels.append(s);
        }
    }
    setExtraSelections(sels);
}

void GCodeEditor::setRunningLine(int line)
{
    if (line == m_runningLine)
        return;
    m_runningLine = line;
    if (line < 0) {
        m_runningTimer->stop();
        showRunningLine();
    } else if (!m_runningTimer->isActive()) {
        m_runningTimer->start();
    }
}

void GCodeEditor::showRunningLine()
{
    if (m_shownRunningLine == m_runningLine)
        return;
    m_shownRunningLine = m_runningLine;
    updateExtraSelections();
    m_lineArea->update();
    if (m_follow && m_runningLine >= 0) {
        // Lines don't wrap, so the scroll bar counts lines. Keep the running
        // line a third of the way down so what's coming next is visible.
        const int visible = std::max(1, viewport()->height() / std::max(1, fontMetrics().height()));
        verticalScrollBar()->setValue(std::max(0, m_runningLine - visible / 3));
    }
}

void GCodeEditor::goToLine(int line)
{
    const QTextBlock b = document()->findBlockByNumber(std::clamp(line, 0, blockCount() - 1));
    setTextCursor(QTextCursor(b));
    centerCursor();
    setFocus();
}

std::pair<int, int> GCodeEditor::selectedLines() const
{
    const QTextCursor c = textCursor();
    const int first = document()->findBlock(c.selectionStart()).blockNumber();
    const QTextBlock lastBlock = document()->findBlock(c.selectionEnd());
    int last = lastBlock.blockNumber();
    // A selection ending at the very start of a line doesn't include it.
    if (c.hasSelection() && last > first && c.selectionEnd() == lastBlock.position())
        --last;
    return {first, last};
}

void GCodeEditor::contextMenuEvent(QContextMenuEvent *e)
{
    QMenu *menu = createStandardContextMenu(e->pos());
    const int line = cursorForPosition(e->pos()).blockNumber();
    menu->addSeparator();
    QAction *run = menu->addAction(tr("Run From Line %1...").arg(line + 1));
    run->setEnabled(!isReadOnly());
    connect(run, &QAction::triggered, this, [this, line] { emit runFromLineRequested(line); });
    menu->exec(e->globalPos());
    delete menu;
}

// ---------------------------------------------------------------------------
// Panel
// ---------------------------------------------------------------------------

GCodeEditorPanel::GCodeEditorPanel(QWidget *parent)
    : QWidget(parent)
    , m_editor(new GCodeEditor(this))
    , m_applyTimer(new QTimer(this))
{
    QStyle *st = style();
    QSettings s;

    m_newAct = new QAction(st->standardIcon(QStyle::SP_FileIcon), tr("&New G-code"), this);
    m_newAct->setToolTip(tr("Start a new, empty program"));
    connect(m_newAct, &QAction::triggered, this, &GCodeEditorPanel::newRequested);

    m_applyAct = new QAction(st->standardIcon(QStyle::SP_BrowserReload), tr("Update Preview"), this);
    m_applyAct->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Return), QKeySequence(Qt::CTRL | Qt::Key_Enter)});
    m_applyAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_applyAct->setToolTip(tr("Use the edited program for the preview and the next run (Ctrl+Enter)"));
    connect(m_applyAct, &QAction::triggered, this, [this] {
        m_applyTimer->stop();
        emit applyRequested();
    });

    m_saveAct = new QAction(st->standardIcon(QStyle::SP_DialogSaveButton), tr("&Save G-code"), this);
    m_saveAct->setShortcut(QKeySequence::Save);
    connect(m_saveAct, &QAction::triggered, this, &GCodeEditorPanel::save);
    m_saveAsAct = new QAction(tr("Save G-code &As..."), this);
    m_saveAsAct->setShortcut(QKeySequence::SaveAs);
    connect(m_saveAsAct, &QAction::triggered, this, &GCodeEditorPanel::saveAs);

    m_findAct = new QAction(tr("Find"), this);
    m_findAct->setShortcut(QKeySequence::Find);
    m_findAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_findAct->setToolTip(tr("Find (Ctrl+F, F3 for the next match)"));
    connect(m_findAct, &QAction::triggered, this, [this] { showFind(false); });
    m_replaceAct = new QAction(tr("Replace"), this);
    m_replaceAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_H));
    m_replaceAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_replaceAct->setToolTip(tr("Find and replace (Ctrl+H)"));
    connect(m_replaceAct, &QAction::triggered, this, [this] { showFind(true); });
    m_gotoAct = new QAction(tr("Go to Line"), this);
    m_gotoAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_G));
    m_gotoAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_gotoAct->setToolTip(tr("Go to a line (Ctrl+G)"));
    connect(m_gotoAct, &QAction::triggered, this, &GCodeEditorPanel::goToLine);
    auto *findNext = new QAction(this);
    findNext->setShortcut(QKeySequence::FindNext);
    findNext->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(findNext, &QAction::triggered, this, [this] { find(false); });
    auto *findPrev = new QAction(this);
    findPrev->setShortcut(QKeySequence::FindPrevious);
    findPrev->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(findPrev, &QAction::triggered, this, [this] { find(true); });
    addActions({m_applyAct, m_findAct, m_replaceAct, m_gotoAct, findNext, findPrev});

    auto *bar = new QToolBar(this);
    bar->setIconSize(QSize(16, 16));
    bar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    bar->addAction(m_newAct);
    bar->addAction(m_saveAct);
    bar->addAction(m_applyAct);
    bar->addSeparator();
    bar->addAction(m_findAct);
    bar->addAction(m_replaceAct);
    bar->addAction(m_gotoAct);
    if (auto *b = qobject_cast<QToolButton *>(bar->widgetForAction(m_newAct)))
        b->setToolButtonStyle(Qt::ToolButtonIconOnly);
    if (auto *b = qobject_cast<QToolButton *>(bar->widgetForAction(m_saveAct)))
        b->setToolButtonStyle(Qt::ToolButtonIconOnly);

    m_liveBox = new QCheckBox(tr("Live preview"), this);
    m_liveBox->setToolTip(tr("Update the 3D preview as you type"));
    m_liveBox->setChecked(s.value(QStringLiteral("editor/livePreview"), true).toBool());
    connect(m_liveBox, &QCheckBox::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("editor/livePreview"), on);
        if (on && m_unapplied && m_editable)
            m_applyTimer->start();
        updateStatus();
    });
    m_followBox = new QCheckBox(tr("Follow job"), this);
    m_followBox->setToolTip(tr("Scroll to the line a running job has reached"));
    m_followBox->setChecked(s.value(QStringLiteral("editor/followJob"), true).toBool());
    m_editor->setFollowRunning(m_followBox->isChecked());
    connect(m_followBox, &QCheckBox::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("editor/followJob"), on);
        m_editor->setFollowRunning(on);
    });

    // Find / replace bar
    m_findBar = new QWidget(this);
    auto *fl = new QVBoxLayout(m_findBar);
    fl->setContentsMargins(4, 2, 4, 2);
    fl->setSpacing(2);
    auto *findRow = new QHBoxLayout;
    m_findEdit = new QLineEdit(m_findBar);
    m_findEdit->setPlaceholderText(tr("Find"));
    m_findEdit->setClearButtonEnabled(true);
    connect(m_findEdit, &QLineEdit::returnPressed, this, [this] { find(false); });
    connect(m_findEdit, &QLineEdit::textChanged, this, [this] { m_findStatus->clear(); });
    auto tool = [this](const QString &text, const QString &tip, auto fn) {
        auto *b = new QToolButton(m_findBar);
        b->setText(text);
        b->setToolTip(tip);
        b->setAutoRaise(true);
        connect(b, &QToolButton::clicked, this, fn);
        return b;
    };
    m_caseBox = new QCheckBox(tr("Aa"), m_findBar);
    m_caseBox->setToolTip(tr("Match case"));
    m_findStatus = new QLabel(m_findBar);
    findRow->addWidget(m_findEdit, 1);
    findRow->addWidget(tool(QStringLiteral("\u25B2"), tr("Previous match (Shift+F3)"), [this] { find(true); }));
    findRow->addWidget(tool(QStringLiteral("\u25BC"), tr("Next match (F3)"), [this] { find(false); }));
    findRow->addWidget(m_caseBox);
    findRow->addWidget(m_findStatus);
    auto *close = tool(QString(), tr("Close"), [this] {
        m_findBar->hide();
        m_editor->setFocus();
    });
    close->setIcon(st->standardIcon(QStyle::SP_TitleBarCloseButton));
    findRow->addWidget(close);
    fl->addLayout(findRow);
    m_replaceRow = new QWidget(m_findBar);
    auto *rl = new QHBoxLayout(m_replaceRow);
    rl->setContentsMargins(0, 0, 0, 0);
    m_replaceEdit = new QLineEdit(m_replaceRow);
    m_replaceEdit->setPlaceholderText(tr("Replace with"));
    connect(m_replaceEdit, &QLineEdit::returnPressed, this, &GCodeEditorPanel::replaceOne);
    rl->addWidget(m_replaceEdit, 1);
    auto *repOne = new QToolButton(m_replaceRow);
    repOne->setText(tr("Replace"));
    connect(repOne, &QToolButton::clicked, this, &GCodeEditorPanel::replaceOne);
    auto *repAll = new QToolButton(m_replaceRow);
    repAll->setText(tr("All"));
    repAll->setToolTip(tr("Replace all matches"));
    connect(repAll, &QToolButton::clicked, this, &GCodeEditorPanel::replaceAll);
    rl->addWidget(repOne);
    rl->addWidget(repAll);
    fl->addWidget(m_replaceRow);
    m_findBar->hide();

    m_status = new QLabel(this);
    m_status->setContentsMargins(6, 2, 6, 2);
    {
        QPalette pal = m_status->palette();
        pal.setColor(QPalette::WindowText, pal.color(QPalette::PlaceholderText));
        m_status->setPalette(pal);
    }

    auto *statusRow = new QHBoxLayout;
    statusRow->setContentsMargins(0, 0, 4, 0);
    statusRow->addWidget(m_status, 1);
    statusRow->addWidget(m_liveBox);
    statusRow->addWidget(m_followBox);

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    lay->addWidget(bar);
    lay->addWidget(m_findBar);
    lay->addWidget(m_editor, 1);
    lay->addLayout(statusRow);

    m_highlighter = new GCodeHighlighter(m_editor->document());

    m_applyTimer->setSingleShot(true);
    m_applyTimer->setInterval(600);
    connect(m_applyTimer, &QTimer::timeout, this, [this] {
        if (m_unapplied && m_editable)
            emit applyRequested();
    });

    connect(m_editor->document(), &QTextDocument::contentsChange, this, [this](int, int removed, int added) {
        if (m_loading || (removed == 0 && added == 0))
            return;
        m_unapplied = true;
        if (m_liveBox->isChecked() && m_liveBox->isEnabled() && m_editable)
            m_applyTimer->start();
        updateActions();
        updateStatus();
    });
    connect(m_editor->document(), &QTextDocument::modificationChanged, this, [this](bool m) {
        updateStatus();
        emit modificationChanged(m);
    });
    connect(m_editor, &QPlainTextEdit::cursorPositionChanged, this, &GCodeEditorPanel::updateStatus);
    connect(m_editor, &GCodeEditor::selectedLinesChanged, this, &GCodeEditorPanel::selectedLinesChanged);
    connect(m_editor, &GCodeEditor::runFromLineRequested, this, &GCodeEditorPanel::runFromLineRequested);

    setFocusProxy(m_editor);
    updateActions();
    updateStatus();
}

void GCodeEditorPanel::setContent(const QString &name, const QString &path, const QStringList &lines)
{
    m_loading = true;
    m_applyTimer->stop();
    m_name = name;
    m_path = path;
    m_warnings.clear();
    // Highlighting runs over the whole document; detach while the text is
    // replaced and leave it off for very large files.
    m_highlighter->setDocument(nullptr);
    m_editor->setRunningLine(-1);
    m_editor->setPlainText(lines.join(QLatin1Char('\n')));
    if (lines.size() <= kHighlightMaxLines)
        m_highlighter->setDocument(m_editor->document());
    m_editor->document()->setModified(false);
    const bool live = lines.size() <= kLivePreviewMaxLines;
    m_liveBox->setEnabled(live);
    m_liveBox->setToolTip(live ? tr("Update the 3D preview as you type")
                               : tr("This file is too large to update the preview while typing; use Update Preview (Ctrl+Enter)"));
    m_unapplied = false;
    m_loading = false;
    updateActions();
    updateStatus();
    emit modificationChanged(false);
}

QStringList GCodeEditorPanel::lines() const
{
    return m_editor->toPlainText().split(QLatin1Char('\n'));
}

bool GCodeEditorPanel::isModified() const
{
    return m_editor->document()->isModified();
}

void GCodeEditorPanel::markApplied()
{
    m_unapplied = false;
    m_applyTimer->stop();
    updateActions();
    updateStatus();
}

void GCodeEditorPanel::setPreviewWarnings(const QStringList &warnings)
{
    m_warnings = warnings;
    updateStatus();
}

void GCodeEditorPanel::setEditable(bool on)
{
    if (on == m_editable)
        return;
    m_editable = on;
    m_editor->setReadOnly(!on);
    if (!on)
        m_applyTimer->stop();
    else
        m_editor->setRunningLine(-1);
    m_editor->updateExtraSelections();
    updateActions();
    updateStatus();
}

void GCodeEditorPanel::updateActions()
{
    m_newAct->setEnabled(m_editable);
    m_applyAct->setEnabled(m_editable && m_unapplied);
    m_replaceAct->setEnabled(m_editable);
    m_replaceRow->setEnabled(m_editable);
}

void GCodeEditorPanel::updateStatus()
{
    const QTextCursor c = m_editor->textCursor();
    QStringList parts;
    parts << tr("Ln %1, Col %2").arg(c.blockNumber() + 1).arg(c.positionInBlock() + 1)
          << tr("%n line(s)", nullptr, m_editor->blockCount());
    if (!m_editable)
        parts << tr("read-only while the job runs");
    else if (isModified())
        parts << tr("modified");
    if (m_editable && m_unapplied && !(m_liveBox->isChecked() && m_liveBox->isEnabled()))
        parts << tr("preview not updated (Ctrl+Enter)");
    if (!m_warnings.isEmpty())
        parts << tr("%n preview warning(s)", nullptr, int(m_warnings.size()));
    m_status->setText(parts.join(QStringLiteral("  \u00B7  ")));
    m_status->setToolTip(m_warnings.join(QLatin1Char('\n')));
}

bool GCodeEditorPanel::writeFile(const QString &path)
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        QMessageBox::warning(this, tr("Save G-code"), tr("Could not save %1:\n%2").arg(path, f.errorString()));
        return false;
    }
    f.write(m_editor->toPlainText().toUtf8());
    if (!f.commit()) {
        QMessageBox::warning(this, tr("Save G-code"), tr("Could not save %1:\n%2").arg(path, f.errorString()));
        return false;
    }
    m_path = path;
    m_name = QFileInfo(path).fileName();
    m_editor->document()->setModified(false);
    QSettings().setValue(QStringLiteral("file/lastDir"), QFileInfo(path).absolutePath());
    emit saved(path);
    return true;
}

bool GCodeEditorPanel::save()
{
    if (m_path.isEmpty())
        return saveAs();
    return writeFile(m_path);
}

bool GCodeEditorPanel::saveAs()
{
    const QString dir = m_path.isEmpty() ? QSettings().value(QStringLiteral("file/lastDir")).toString() : QFileInfo(m_path).absolutePath();
    QString suggested = m_path.isEmpty() ? m_name : QFileInfo(m_path).fileName();
    if (suggested.isEmpty())
        suggested = QStringLiteral("untitled.gcode");
    else if (QFileInfo(suggested).suffix().isEmpty() || suggested.contains(QLatin1Char(' ')))
        suggested = QFileInfo(suggested).completeBaseName().replace(QLatin1Char(' '), QLatin1Char('_')) + QStringLiteral(".gcode");
    const QString path = QFileDialog::getSaveFileName(this, tr("Save G-code"), dir + QLatin1Char('/') + suggested,
        tr("G-code (*.gcode *.nc *.ngc *.tap *.gc *.g *.cnc *.txt);;All files (*)"));
    if (path.isEmpty())
        return false;
    return writeFile(path);
}

bool GCodeEditorPanel::maybeSave(const QString &question)
{
    if (!isModified())
        return true;
    const auto answer = QMessageBox::warning(this, tr("Unsaved G-code"),
        tr("%1 has been edited but not saved.\n\n%2").arg(m_name.isEmpty() ? tr("The program") : m_name, question),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Save)
        return save();
    return answer == QMessageBox::Discard;
}

void GCodeEditorPanel::showFind(bool replace)
{
    m_findBar->show();
    m_replaceRow->setVisible(replace);
    const QString sel = m_editor->textCursor().selectedText();
    if (!sel.isEmpty() && !sel.contains(QChar::ParagraphSeparator))
        m_findEdit->setText(sel);
    m_findEdit->setFocus();
    m_findEdit->selectAll();
}

bool GCodeEditorPanel::find(bool backward)
{
    const QString text = m_findEdit->text();
    if (text.isEmpty()) {
        showFind(m_replaceRow->isVisible() && m_findBar->isVisible());
        return false;
    }
    QTextDocument::FindFlags flags;
    if (backward)
        flags |= QTextDocument::FindBackward;
    if (m_caseBox->isChecked())
        flags |= QTextDocument::FindCaseSensitively;
    if (m_editor->find(text, flags)) {
        m_findStatus->clear();
        return true;
    }
    // Wrap around.
    const QTextCursor saved = m_editor->textCursor();
    QTextCursor c(m_editor->document());
    c.movePosition(backward ? QTextCursor::End : QTextCursor::Start);
    m_editor->setTextCursor(c);
    if (m_editor->find(text, flags)) {
        m_findStatus->setText(tr("wrapped"));
        return true;
    }
    m_editor->setTextCursor(saved);
    m_findStatus->setText(tr("not found"));
    return false;
}

void GCodeEditorPanel::replaceOne()
{
    if (!m_editable)
        return;
    const QString text = m_findEdit->text();
    if (text.isEmpty())
        return;
    QTextCursor c = m_editor->textCursor();
    const Qt::CaseSensitivity cs = m_caseBox->isChecked() ? Qt::CaseSensitive : Qt::CaseInsensitive;
    if (c.hasSelection() && c.selectedText().compare(text, cs) == 0)
        c.insertText(m_replaceEdit->text());
    find(false);
}

void GCodeEditorPanel::replaceAll()
{
    if (!m_editable)
        return;
    const QString text = m_findEdit->text();
    if (text.isEmpty())
        return;
    QTextDocument::FindFlags flags;
    if (m_caseBox->isChecked())
        flags |= QTextDocument::FindCaseSensitively;
    int count = 0;
    QTextCursor edit(m_editor->document());
    edit.beginEditBlock(); // one undo step
    QTextCursor c(m_editor->document());
    while (true) {
        c = m_editor->document()->find(text, c, flags);
        if (c.isNull())
            break;
        c.insertText(m_replaceEdit->text());
        ++count;
    }
    edit.endEditBlock();
    m_findStatus->setText(tr("%n replaced", nullptr, count));
}

void GCodeEditorPanel::goToLine()
{
    bool ok = false;
    const int line = QInputDialog::getInt(this, tr("Go to Line"), tr("Line (1 - %1):").arg(m_editor->blockCount()),
                                          m_editor->textCursor().blockNumber() + 1, 1, m_editor->blockCount(), 1, &ok);
    if (ok)
        m_editor->goToLine(line - 1);
}
