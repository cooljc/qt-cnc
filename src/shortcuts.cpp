#include "shortcuts.h"

#include "jogwidget.h"

#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QHeaderView>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QTableWidget>
#include <QTextEdit>
#include <QVBoxLayout>

namespace {

const QString kGroup = QStringLiteral("shortcuts/");

QKeySequence comboFromEvent(const QKeyEvent *e)
{
    Qt::KeyboardModifiers mods = e->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    const int key = e->key();
    // "+" typed as Shift+= should match a binding of "+".
    const QString text = e->text();
    if ((mods & Qt::ShiftModifier) && !text.isEmpty() && text.at(0).isPrint() && !text.at(0).isLetter())
        mods &= ~Qt::ShiftModifier;
    return QKeySequence(QKeyCombination(mods, Qt::Key(key)));
}

} // namespace

const QVector<Shortcuts::Def> &Shortcuts::definitions()
{
    static const QVector<Def> defs = {
        {QStringLiteral("jog.dir.x+"), tr("Jog"), tr("Jog X+"), QKeySequence(Qt::Key_Right)},
        {QStringLiteral("jog.dir.x-"), tr("Jog"), tr("Jog X-"), QKeySequence(Qt::Key_Left)},
        {QStringLiteral("jog.dir.y+"), tr("Jog"), tr("Jog Y+"), QKeySequence(Qt::Key_Up)},
        {QStringLiteral("jog.dir.y-"), tr("Jog"), tr("Jog Y-"), QKeySequence(Qt::Key_Down)},
        {QStringLiteral("jog.dir.z+"), tr("Jog"), tr("Jog Z+"), QKeySequence(Qt::Key_PageUp)},
        {QStringLiteral("jog.dir.z-"), tr("Jog"), tr("Jog Z-"), QKeySequence(Qt::Key_PageDown)},
        {QStringLiteral("jog.dir.a+"), tr("Jog"), tr("Jog A+"), QKeySequence(Qt::Key_2)},
        {QStringLiteral("jog.dir.a-"), tr("Jog"), tr("Jog A-"), QKeySequence(Qt::Key_1)},
        {QStringLiteral("jog.stepUp"), tr("Jog"), tr("Larger step"), QKeySequence(Qt::Key_Plus)},
        {QStringLiteral("jog.stepDown"), tr("Jog"), tr("Smaller step"), QKeySequence(Qt::Key_Minus)},
        {QStringLiteral("jog.rateUp"), tr("Jog"), tr("Faster jog speed"), QKeySequence(Qt::Key_Period)},
        {QStringLiteral("jog.rateDown"), tr("Jog"), tr("Slower jog speed"), QKeySequence(Qt::Key_0)},
        {QStringLiteral("jog.incremental"), tr("Jog"), tr("Incremental jog mode"), QKeySequence(Qt::Key_Slash)},
        {QStringLiteral("jog.continuous"), tr("Jog"), tr("Continuous jog mode"), QKeySequence(Qt::Key_Asterisk)},
        {QStringLiteral("job.run"), tr("Job"), tr("Run job"), QKeySequence(Qt::Key_F5)},
        {QStringLiteral("job.pause"), tr("Job"), tr("Pause / resume"), QKeySequence(Qt::Key_Space)},
        {QStringLiteral("job.stop"), tr("Job"), tr("Stop (job or jog)"), QKeySequence(Qt::Key_Escape)},
        {QStringLiteral("machine.home"), tr("Machine"), tr("Home"), QKeySequence(Qt::Key_Home)},
        {QStringLiteral("machine.unlock"), tr("Machine"), tr("Unlock alarm"), QKeySequence(Qt::Key_End)},
        {QStringLiteral("machine.zeroAll"), tr("Machine"), tr("Set work zero (all axes)"), QKeySequence(Qt::Key_Insert)},
        {QStringLiteral("machine.gotoZero"), tr("Machine"), tr("Go to work zero"), QKeySequence(Qt::Key_Delete)},
        {QStringLiteral("ov.feedUp"), tr("Overrides"), tr("Feed override +10%"), QKeySequence()},
        {QStringLiteral("ov.feedDown"), tr("Overrides"), tr("Feed override -10%"), QKeySequence()},
        {QStringLiteral("ov.spindleUp"), tr("Overrides"), tr("Spindle override +10%"), QKeySequence()},
        {QStringLiteral("ov.spindleDown"), tr("Overrides"), tr("Spindle override -10%"), QKeySequence()},
        {QStringLiteral("view.console"), tr("View"), tr("Focus the console input"), QKeySequence(Qt::Key_F6)},
    };
    return defs;
}

Shortcuts::Shortcuts(QObject *parent)
    : QObject(parent)
{
    QSettings s;
    for (const Def &d : definitions()) {
        const QVariant v = s.value(kGroup + d.id);
        m_keys.insert(d.id, v.isValid() ? QKeySequence::fromString(v.toString(), QKeySequence::PortableText) : d.defaultKey);
    }
}

void Shortcuts::setKeys(const QHash<QString, QKeySequence> &keys)
{
    QSettings s;
    for (const Def &d : definitions()) {
        const QKeySequence k = keys.value(d.id);
        m_keys.insert(d.id, k);
        s.setValue(kGroup + d.id, k.toString(QKeySequence::PortableText));
    }
    apply();
    emit changed();
}

void Shortcuts::bindAction(const QString &id, QAction *action)
{
    m_actions.insert(id, action);
    action->setShortcut(m_keys.value(id));
}

void Shortcuts::apply()
{
    for (auto it = m_actions.cbegin(); it != m_actions.cend(); ++it) {
        if (it.value())
            it.value()->setShortcut(m_keys.value(it.key()));
    }
}

QString Shortcuts::conflict(const QKeySequence &key, const QString &exceptId) const
{
    if (key.isEmpty())
        return {};
    for (const Def &d : definitions()) {
        if (d.id != exceptId && m_keys.value(d.id) == key)
            return d.label;
    }
    const auto extra = extraShortcuts();
    for (auto it = extra.cbegin(); it != extra.cend(); ++it) {
        if (it.value() == key && it.key() != exceptId)
            return it.key();
    }
    return {};
}

// ---------------------------------------------------------------------------

KeyJogFilter::KeyJogFilter(Shortcuts *shortcuts, JogWidget *jog, QWidget *mainWindow)
    : QObject(mainWindow)
    , m_shortcuts(shortcuts)
    , m_jog(jog)
    , m_main(mainWindow)
{
    qApp->installEventFilter(this);
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState st) {
        if (st != Qt::ApplicationActive)
            releaseAll();
    });
}

bool KeyJogFilter::acceptsKeys() const
{
    if (QApplication::activeModalWidget() || QApplication::activePopupWidget())
        return false;
    QWidget *win = QApplication::activeWindow();
    if (!win)
        return false;
    const bool ours = win == m_main || (qobject_cast<QDockWidget *>(win) && win->parentWidget() == m_main)
        || win->property("qtcnc_jogKeys").toBool();
    if (!ours)
        return false;
    QWidget *f = QApplication::focusWidget();
    if (!f)
        return true;
    if (auto *le = qobject_cast<QLineEdit *>(f))
        return le->isReadOnly();
    if (auto *te = qobject_cast<QTextEdit *>(f))
        return te->isReadOnly();
    if (auto *pe = qobject_cast<QPlainTextEdit *>(f))
        return pe->isReadOnly();
    if (qobject_cast<QAbstractSpinBox *>(f) || qobject_cast<QKeySequenceEdit *>(f))
        return false;
    if (auto *cb = qobject_cast<QComboBox *>(f))
        return !cb->isEditable();
    return true;
}

bool KeyJogFilter::eventFilter(QObject *obj, QEvent *e)
{
    Q_UNUSED(obj)
    switch (e->type()) {
    case QEvent::KeyPress:
    case QEvent::ShortcutOverride: {
        auto *ke = static_cast<QKeyEvent *>(e);
        const QKeySequence combo = comboFromEvent(ke);
        QString id;
        for (const Shortcuts::Def &d : Shortcuts::definitions()) {
            if (Shortcuts::isJogDirection(d.id) && !m_shortcuts->key(d.id).isEmpty() && m_shortcuts->key(d.id) == combo) {
                id = d.id;
                break;
            }
        }
        if (id.isEmpty() || !acceptsKeys())
            return false;
        if (e->type() == QEvent::ShortcutOverride) {
            e->accept(); // keep it from triggering an action; handled as a key press
            return true;
        }
        if (ke->isAutoRepeat())
            return true; // held key: already moving (or one step only)
        if (m_jog->isContinuous()) {
            // By physical key: with Shift pressed meanwhile, '2' is released as '@'.
            m_held.insert(ke->nativeScanCode() ? ke->nativeScanCode() : quint32(ke->key()), id);
            updateHeld();
        } else {
            JogWidget::Dirs dir{};
            const int axis = QStringLiteral("xyza").indexOf(id.at(8));
            dir[axis] = id.endsWith(QLatin1Char('+')) ? 1 : -1;
            m_jog->stepJog(dir);
        }
        return true;
    }
    case QEvent::KeyRelease: {
        auto *ke = static_cast<QKeyEvent *>(e);
        const quint32 id = ke->nativeScanCode() ? ke->nativeScanCode() : quint32(ke->key());
        if (ke->isAutoRepeat() || !m_held.contains(id))
            return false;
        // Match on the physical key alone: modifiers changing while it was held must still stop the jog.
        m_held.remove(id);
        updateHeld();
        return true;
    }
    case QEvent::ApplicationDeactivate:
        releaseAll();
        return false;
    default:
        return false;
    }
}

void KeyJogFilter::releaseAll()
{
    if (m_held.isEmpty())
        return;
    m_held.clear();
    updateHeld();
}

void KeyJogFilter::updateHeld()
{
    JogWidget::Dirs dir{};
    for (const QString &id : std::as_const(m_held)) {
        const int axis = QStringLiteral("xyza").indexOf(id.at(8));
        dir[axis] = id.endsWith(QLatin1Char('+')) ? 1 : -1;
    }
    m_jog->setHeld(dir);
}

// ---------------------------------------------------------------------------

ShortcutsDialog::ShortcutsDialog(Shortcuts *shortcuts, QWidget *parent)
    : QDialog(parent)
    , m_shortcuts(shortcuts)
{
    setWindowTitle(tr("Keyboard Shortcuts"));
    resize(560, 640);

    auto *intro = new QLabel(tr("Click a shortcut and press the new key. Jog keys move the machine while held "
                                "in continuous mode, or one step per press in incremental mode. Shortcuts are "
                                "ignored while typing in a text field."),
                             this);
    intro->setWordWrap(true);

    m_table = new QTableWidget(int(Shortcuts::definitions().size()), 3, this);
    m_table->setHorizontalHeaderLabels({tr("Group"), tr("Action"), tr("Key")});
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->setSelectionMode(QAbstractItemView::NoSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);

    for (int row = 0; row < Shortcuts::definitions().size(); ++row) {
        const Shortcuts::Def &d = Shortcuts::definitions().at(row);
        m_table->setItem(row, 0, new QTableWidgetItem(d.group));
        m_table->setItem(row, 1, new QTableWidgetItem(d.label));
        auto *keyEdit = new QKeySequenceEdit(m_table);
        keyEdit->setMaximumSequenceLength(1);
        keyEdit->setClearButtonEnabled(true);
        connect(keyEdit, &QKeySequenceEdit::editingFinished, this, [this, row] { edit(row); });
        connect(keyEdit, &QKeySequenceEdit::keySequenceChanged, this, [this, row](const QKeySequence &k) {
            if (k.isEmpty())
                edit(row); // cleared
        });
        m_table->setCellWidget(row, 2, keyEdit);
    }
    m_table->setColumnWidth(2, 170);
    load(m_shortcuts->keys());

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this, [this] {
        QHash<QString, QKeySequence> defs;
        for (const Shortcuts::Def &d : Shortcuts::definitions())
            defs.insert(d.id, d.defaultKey);
        load(defs);
    });

    auto *lay = new QVBoxLayout(this);
    lay->addWidget(intro);
    lay->addWidget(m_table, 1);
    lay->addWidget(buttons);
}

void ShortcutsDialog::load(const QHash<QString, QKeySequence> &keys)
{
    for (int row = 0; row < Shortcuts::definitions().size(); ++row) {
        auto *edit = static_cast<QKeySequenceEdit *>(m_table->cellWidget(row, 2));
        const QSignalBlocker block(edit);
        edit->setKeySequence(keys.value(Shortcuts::definitions().at(row).id));
        edit->setProperty("accepted", QVariant::fromValue(edit->keySequence()));
    }
}

QHash<QString, QKeySequence> ShortcutsDialog::current() const
{
    QHash<QString, QKeySequence> out;
    for (int row = 0; row < Shortcuts::definitions().size(); ++row) {
        auto *edit = static_cast<QKeySequenceEdit *>(m_table->cellWidget(row, 2));
        out.insert(Shortcuts::definitions().at(row).id, edit->property("accepted").value<QKeySequence>());
    }
    return out;
}

void ShortcutsDialog::edit(int row)
{
    auto *edit = static_cast<QKeySequenceEdit *>(m_table->cellWidget(row, 2));
    const QKeySequence key = edit->keySequence();
    const QString id = Shortcuts::definitions().at(row).id;
    QString usedBy;
    if (!key.isEmpty()) {
        const auto cur = current();
        for (const Shortcuts::Def &d : Shortcuts::definitions()) {
            if (d.id != id && cur.value(d.id) == key)
                usedBy = d.label;
        }
        const auto extra = m_shortcuts->extraShortcuts();
        for (auto it = extra.cbegin(); usedBy.isEmpty() && it != extra.cend(); ++it) {
            if (it.value() == key)
                usedBy = it.key();
        }
    }
    if (!usedBy.isEmpty()) {
        QMessageBox::warning(this, windowTitle(), tr("%1 is already used by \"%2\".").arg(key.toString(QKeySequence::NativeText), usedBy));
        const QSignalBlocker block(edit);
        edit->setKeySequence(edit->property("accepted").value<QKeySequence>());
        return;
    }
    edit->setProperty("accepted", QVariant::fromValue(key));
}

void ShortcutsDialog::accept()
{
    m_shortcuts->setKeys(current());
    QDialog::accept();
}
