#pragma once

#include <QPlainTextEdit>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QWidget>

class QAction;
class QCheckBox;
class QLabel;
class QLineEdit;
class QTimer;
class QToolButton;

// Colours G-code: G and M words, axis and arc words, feed/speed/tool,
// line numbers, comments, Grbl '$' commands, and anything that isn't valid.
class GCodeHighlighter : public QSyntaxHighlighter
{
    Q_OBJECT
public:
    explicit GCodeHighlighter(QTextDocument *doc);

protected:
    void highlightBlock(const QString &text) override;

private:
    QTextCharFormat m_g, m_m, m_axis, m_arc, m_feed, m_tool, m_lineNo, m_param, m_comment, m_system, m_error;
};

// Plain-text G-code editor with line numbers, the current line and the line
// a running job has reached highlighted. Lines are numbered from 1 on
// screen; the API uses 0-based line indices, as the rest of qt-cnc does.
class GCodeEditor : public QPlainTextEdit
{
    Q_OBJECT
public:
    explicit GCodeEditor(QWidget *parent = nullptr);

    // The line a running job has reached (-1 clears). Cheap to call often:
    // the display is updated at most every 100 ms.
    void setRunningLine(int line);
    void setFollowRunning(bool on) { m_follow = on; }
    void goToLine(int line);
    // First and last line touched by the cursor or selection.
    std::pair<int, int> selectedLines() const;

    // Current-line and running-line highlights (after a read-only change).
    void updateExtraSelections();
    int lineNumberAreaWidth() const;
    void paintLineNumbers(QPaintEvent *e);

signals:
    void selectedLinesChanged(int first, int last);
    void runFromLineRequested(int line);

protected:
    void resizeEvent(QResizeEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;

private:
    void updateLineNumberArea(const QRect &rect, int dy);
    void showRunningLine();

    QWidget *m_lineArea;
    QTimer *m_runningTimer;
    int m_runningLine = -1;
    int m_shownRunningLine = -1;
    bool m_follow = true;
    std::pair<int, int> m_lastSelection{-1, -1};
};

// The editor panel: editor, toolbar, find/replace bar and status line. It
// holds the text and file name; the main window decides when edits are
// applied to the loaded job (applyRequested) and when editing is allowed.
class GCodeEditorPanel : public QWidget
{
    Q_OBJECT
public:
    explicit GCodeEditorPanel(QWidget *parent = nullptr);

    // Replaces the text. path is empty for generated or new programs.
    void setContent(const QString &name, const QString &path, const QStringList &lines);
    QStringList lines() const;
    QString name() const { return m_name; }
    QString path() const { return m_path; }

    bool isModified() const;          // changed since loaded or saved
    bool hasUnappliedChanges() const { return m_unapplied; }
    void markApplied();
    void setPreviewWarnings(const QStringList &warnings);

    // Editing is turned off while a job runs.
    void setEditable(bool on);
    bool isEditable() const { return m_editable; }
    void setRunningLine(int line) { m_editor->setRunningLine(line); }
    std::pair<int, int> selectedLines() const { return m_editor->selectedLines(); }

    bool save();
    bool saveAs();
    // Asks to save unsaved changes before they would be lost. Returns false
    // if the user cancelled.
    bool maybeSave(const QString &question);

    QAction *newAction() const { return m_newAct; }
    QAction *saveAction() const { return m_saveAct; }
    QAction *saveAsAction() const { return m_saveAsAct; }
    QAction *applyAction() const { return m_applyAct; }
    GCodeEditor *editor() const { return m_editor; }

    // Above this many lines the preview is not updated while typing.
    static constexpr int kLivePreviewMaxLines = 20000;
    // Above this many lines there is no syntax highlighting.
    static constexpr int kHighlightMaxLines = 200000;

signals:
    void applyRequested();
    void newRequested();
    void saved(const QString &path);
    void modificationChanged(bool modified);
    void selectedLinesChanged(int first, int last);
    void runFromLineRequested(int line);

private:
    bool writeFile(const QString &path);
    void showFind(bool replace);
    bool find(bool backward);
    void replaceOne();
    void replaceAll();
    void goToLine();
    void updateStatus();
    void updateActions();

    GCodeEditor *m_editor;
    GCodeHighlighter *m_highlighter = nullptr;
    QWidget *m_findBar;
    QLineEdit *m_findEdit;
    QLineEdit *m_replaceEdit;
    QWidget *m_replaceRow;
    QCheckBox *m_caseBox;
    QCheckBox *m_liveBox;
    QCheckBox *m_followBox;
    QLabel *m_status;
    QLabel *m_findStatus;
    QTimer *m_applyTimer;
    QAction *m_newAct;
    QAction *m_applyAct;
    QAction *m_saveAct;
    QAction *m_saveAsAct;
    QAction *m_findAct;
    QAction *m_replaceAct;
    QAction *m_gotoAct;

    QString m_name;
    QString m_path;
    QStringList m_warnings;
    bool m_loading = false;
    bool m_unapplied = false;
    bool m_editable = true;
};
