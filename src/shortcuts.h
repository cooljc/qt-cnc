#pragma once

#include <QDialog>
#include <QHash>
#include <QKeySequence>
#include <QKeySequenceEdit>
#include <QObject>
#include <QPointer>
#include <QSet>

#include <functional>

// Restricts a QKeySequenceEdit to a single key combination.
inline void limitToOneKey(QKeySequenceEdit *edit)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    edit->setMaximumSequenceLength(1);
#else
    QObject::connect(edit, &QKeySequenceEdit::keySequenceChanged, edit, [edit](const QKeySequence &k) {
        if (k.count() > 1)
            edit->setKeySequence(QKeySequence(k[0]));
    });
#endif
}

class JogWidget;
class QAction;
class QTableWidget;

// Configurable keyboard shortcuts (like OpenBuilds CONTROL's). Jog direction
// keys act while held (see KeyJogFilter); everything else is a QAction whose
// shortcut is kept in sync with the saved binding.
class Shortcuts : public QObject
{
    Q_OBJECT
public:
    struct Def
    {
        QString id;
        QString group;
        QString label;
        QKeySequence defaultKey;
    };
    static const QVector<Def> &definitions();
    static bool isJogDirection(const QString &id) { return id.startsWith(QLatin1String("jog.dir.")); }

    explicit Shortcuts(QObject *parent = nullptr);

    QKeySequence key(const QString &id) const { return m_keys.value(id); }
    void setKeys(const QHash<QString, QKeySequence> &keys); // saves and applies
    const QHash<QString, QKeySequence> &keys() const { return m_keys; }

    // Keeps the action's shortcut equal to the binding for id.
    void bindAction(const QString &id, QAction *action);

    // Other shortcuts to check for conflicts (e.g. macros): label -> key.
    void setExtraShortcuts(std::function<QHash<QString, QKeySequence>()> fn) { m_extra = std::move(fn); }
    QHash<QString, QKeySequence> extraShortcuts() const { return m_extra ? m_extra() : QHash<QString, QKeySequence>{}; }
    // Description of what already uses key (ignoring 'exceptId'), or empty.
    QString conflict(const QKeySequence &key, const QString &exceptId) const;

signals:
    void changed();

private:
    void apply();

    QHash<QString, QKeySequence> m_keys;
    QHash<QString, QPointer<QAction>> m_actions;
    std::function<QHash<QString, QKeySequence>()> m_extra;
};

// Application event filter for the jog keys: press and hold to jog
// (continuous mode) or one step per press (incremental mode). Keys are
// ignored while typing in a text field or when a dialog is active, and all
// jogging stops when the application loses focus.
class KeyJogFilter : public QObject
{
    Q_OBJECT
public:
    KeyJogFilter(Shortcuts *shortcuts, JogWidget *jog, QWidget *mainWindow);

protected:
    bool eventFilter(QObject *obj, QEvent *e) override;

private:
    bool acceptsKeys() const;
    void releaseAll();
    void updateHeld();

    Shortcuts *m_shortcuts;
    JogWidget *m_jog;
    QWidget *m_main;
    QHash<quint32, QString> m_held; // physical key (scan code, else Qt key) -> jog id
};

class ShortcutsDialog : public QDialog
{
    Q_OBJECT
public:
    explicit ShortcutsDialog(Shortcuts *shortcuts, QWidget *parent = nullptr);

    void accept() override;

private:
    void load(const QHash<QString, QKeySequence> &keys);
    void edit(int row);
    QHash<QString, QKeySequence> current() const;

    Shortcuts *m_shortcuts;
    QTableWidget *m_table;
};
