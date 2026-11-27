#pragma once

#include <QDialog>
#include <QJsonObject>
#include <QKeySequence>
#include <QVector>
#include <QWidget>

class QAction;
class QComboBox;
class QGridLayout;
class QKeySequenceEdit;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class Shortcuts;

// A macro button, stored in the same JSON shape as OpenBuilds CONTROL so
// exported macros can be imported either way.
struct Macro
{
    QString title;
    QString tooltip;
    QString codeType = QStringLiteral("gcode"); // "gcode" or "javascript"
    QString gcode;
    QString javascript; // kept for round-tripping; not runnable here
    QString colour;     // OpenBuilds colour class: primary, success, alert...
    QString icon;       // OpenBuilds Font Awesome class, kept for round-tripping
    QKeySequence shortcut;
    bool jsRunOnStartup = false;

    bool isGcode() const { return codeType != QLatin1String("javascript"); }

    static Macro fromJson(const QJsonObject &o);
    QJsonObject toJson() const;
};

namespace MacroFormat {
// OpenBuilds shortcut strings ("ctrl+shift+f", "alt+up", "+") <-> QKeySequence.
QKeySequence parseShortcut(const QString &s);
QString formatShortcut(const QKeySequence &k);
// The colour for an OpenBuilds colour class (invalid QColor for the default).
QString colourHex(const QString &cls);
} // namespace MacroFormat

class MacroWidget : public QWidget
{
    Q_OBJECT
public:
    MacroWidget(Shortcuts *shortcuts, QWidget *shortcutHost, QWidget *parent = nullptr);

    const QVector<Macro> &macros() const { return m_macros; }
    void setRunEnabled(bool enabled);

signals:
    void runRequested(const Macro &macro);

private:
    void rebuild();
    void save();
    void editMacro(int index); // -1 = new
    void importMacros();
    void exportMacros(int index); // -1 = all
    void showMenu(int index, const QPoint &globalPos);

    Shortcuts *m_shortcuts;
    QWidget *m_shortcutHost;
    QVector<Macro> m_macros;
    QWidget *m_grid;
    QGridLayout *m_gridLayout;
    QList<QAction *> m_actions;
    bool m_runEnabled = false;
};

class MacroDialog : public QDialog
{
    Q_OBJECT
public:
    MacroDialog(const Macro &macro, Shortcuts *shortcuts, const QVector<Macro> &others, QWidget *parent = nullptr);
    Macro macro() const;
    void accept() override;

private:
    Macro m_macro;
    Shortcuts *m_shortcuts;
    QVector<Macro> m_others;
    QLineEdit *m_title;
    QLineEdit *m_tooltip;
    QComboBox *m_colour;
    QKeySequenceEdit *m_key;
    QPlainTextEdit *m_code;
};
