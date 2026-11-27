#include "macros.h"

#include "shortcuts.h"

#include <QAction>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGridLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

const QString kSettingsKey = QStringLiteral("macros/json");

struct ColourClass
{
    const char *cls;
    const char *label;
    const char *hex;
};
// Metro 4 colours used by OpenBuilds CONTROL's macro buttons.
const ColourClass kColours[] = {
    {"", QT_TRANSLATE_NOOP("MacroDialog", "Default"), ""},
    {"primary", QT_TRANSLATE_NOOP("MacroDialog", "Blue"), "#0366d6"},
    {"info", QT_TRANSLATE_NOOP("MacroDialog", "Light blue"), "#1ba1e2"},
    {"secondary", QT_TRANSLATE_NOOP("MacroDialog", "Blue-grey"), "#647687"},
    {"success", QT_TRANSLATE_NOOP("MacroDialog", "Green"), "#60a917"},
    {"alert", QT_TRANSLATE_NOOP("MacroDialog", "Red"), "#ce352c"},
    {"warning", QT_TRANSLATE_NOOP("MacroDialog", "Orange"), "#fa6800"},
    {"yellow", QT_TRANSLATE_NOOP("MacroDialog", "Yellow"), "#e3c800"},
    {"dark", QT_TRANSLATE_NOOP("MacroDialog", "Dark"), "#1d1d1d"},
    {"light", QT_TRANSLATE_NOOP("MacroDialog", "Light"), "#f8f8f8"},
};

const QHash<QString, Qt::Key> &keyNames()
{
    static const QHash<QString, Qt::Key> k = {
        {QStringLiteral("space"), Qt::Key_Space},   {QStringLiteral("esc"), Qt::Key_Escape},
        {QStringLiteral("left"), Qt::Key_Left},     {QStringLiteral("right"), Qt::Key_Right},
        {QStringLiteral("up"), Qt::Key_Up},         {QStringLiteral("down"), Qt::Key_Down},
        {QStringLiteral("del"), Qt::Key_Delete},    {QStringLiteral("insert"), Qt::Key_Insert},
        {QStringLiteral("home"), Qt::Key_Home},     {QStringLiteral("end"), Qt::Key_End},
        {QStringLiteral("pageup"), Qt::Key_PageUp}, {QStringLiteral("pagedown"), Qt::Key_PageDown},
        {QStringLiteral("enter"), Qt::Key_Return},  {QStringLiteral("tab"), Qt::Key_Tab},
        {QStringLiteral("backspace"), Qt::Key_Backspace},
    };
    return k;
}

} // namespace

// ---------------------------------------------------------------------------

namespace MacroFormat {

QKeySequence parseShortcut(const QString &str)
{
    QString s = str.trimmed().toLower();
    if (s.isEmpty())
        return {};
    // The key itself may be "+" ("ctrl++").
    QString key;
    if (s.endsWith(QLatin1String("++")) || s == QLatin1String("+")) {
        key = QStringLiteral("+");
        s.chop(s == QLatin1String("+") ? 1 : 2);
    } else {
        const int plus = s.lastIndexOf(QLatin1Char('+'));
        key = s.mid(plus + 1);
        s = plus >= 0 ? s.left(plus) : QString();
    }
    Qt::KeyboardModifiers mods;
    for (const QString &m : s.split(QLatin1Char('+'), Qt::SkipEmptyParts)) {
        if (m == QLatin1String("ctrl"))
            mods |= Qt::ControlModifier;
        else if (m == QLatin1String("alt"))
            mods |= Qt::AltModifier;
        else if (m == QLatin1String("shift"))
            mods |= Qt::ShiftModifier;
        else if (m == QLatin1String("meta") || m == QLatin1String("cmd"))
            mods |= Qt::MetaModifier;
    }
    if (keyNames().contains(key))
        return QKeySequence(QKeyCombination(mods, keyNames().value(key)));
    const QKeySequence k = QKeySequence::fromString(key, QKeySequence::PortableText);
    if (k.isEmpty())
        return {};
    return QKeySequence(QKeyCombination(mods, k[0].key()));
}

QString formatShortcut(const QKeySequence &k)
{
    if (k.isEmpty())
        return {};
    const QKeyCombination c = k[0];
    QString out;
    if (c.keyboardModifiers() & Qt::AltModifier)
        out += QStringLiteral("alt+");
    if (c.keyboardModifiers() & Qt::ControlModifier)
        out += QStringLiteral("ctrl+");
    if (c.keyboardModifiers() & Qt::MetaModifier)
        out += QStringLiteral("meta+");
    if (c.keyboardModifiers() & Qt::ShiftModifier)
        out += QStringLiteral("shift+");
    QString name = keyNames().key(c.key());
    if (name.isEmpty())
        name = QKeySequence(c.key()).toString(QKeySequence::PortableText).toLower();
    return out + name;
}

QString colourHex(const QString &cls)
{
    for (const ColourClass &c : kColours) {
        if (cls == QLatin1String(c.cls))
            return QString::fromLatin1(c.hex);
    }
    return {};
}

} // namespace MacroFormat

Macro Macro::fromJson(const QJsonObject &o)
{
    Macro m;
    m.title = o.value(QStringLiteral("title")).toString();
    m.tooltip = o.value(QStringLiteral("tooltip")).toString();
    m.codeType = o.value(QStringLiteral("codetype")).toString(QStringLiteral("gcode"));
    m.gcode = o.value(QStringLiteral("gcode")).toString();
    m.javascript = o.value(QStringLiteral("javascript")).toString();
    m.colour = o.value(QStringLiteral("class")).toString();
    m.icon = o.value(QStringLiteral("icon")).toString();
    m.shortcut = MacroFormat::parseShortcut(o.value(QStringLiteral("macrokeyboardshortcut")).toString());
    m.jsRunOnStartup = o.value(QStringLiteral("jsrunonstartup")).toBool();
    return m;
}

QJsonObject Macro::toJson() const
{
    QJsonObject o;
    o.insert(QStringLiteral("title"), title);
    o.insert(QStringLiteral("tooltip"), tooltip);
    o.insert(QStringLiteral("codetype"), codeType);
    o.insert(QStringLiteral("gcode"), gcode);
    o.insert(QStringLiteral("javascript"), javascript);
    o.insert(QStringLiteral("class"), colour);
    o.insert(QStringLiteral("icon"), icon.isEmpty() ? QStringLiteral("far fa-question-circle") : icon);
    o.insert(QStringLiteral("macrokeyboardshortcut"), MacroFormat::formatShortcut(shortcut));
    o.insert(QStringLiteral("jsrunonstartup"), jsRunOnStartup);
    return o;
}

// ---------------------------------------------------------------------------

MacroWidget::MacroWidget(Shortcuts *shortcuts, QWidget *shortcutHost, QWidget *parent)
    : QWidget(parent)
    , m_shortcuts(shortcuts)
    , m_shortcutHost(shortcutHost)
{
    const QJsonArray arr = QJsonDocument::fromJson(QSettings().value(kSettingsKey).toByteArray()).array();
    for (const QJsonValue &v : arr)
        m_macros.append(Macro::fromJson(v.toObject()));

    m_shortcuts->setExtraShortcuts([this] {
        QHash<QString, QKeySequence> out;
        for (const Macro &m : std::as_const(m_macros)) {
            if (!m.shortcut.isEmpty())
                out.insert(tr("Macro \"%1\"").arg(m.title), m.shortcut);
        }
        return out;
    });

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    m_grid = new QWidget(scroll);
    m_gridLayout = new QGridLayout(m_grid);
    m_gridLayout->setContentsMargins(0, 0, 0, 0);
    m_gridLayout->setSpacing(4);
    scroll->setWidget(m_grid);

    auto *add = new QToolButton(this);
    add->setText(tr("New macro"));
    connect(add, &QToolButton::clicked, this, [this] { editMacro(-1); });
    auto *imp = new QToolButton(this);
    imp->setText(tr("Import..."));
    imp->setToolTip(tr("Import macros exported from qt-cnc or OpenBuilds CONTROL (.json)"));
    connect(imp, &QToolButton::clicked, this, &MacroWidget::importMacros);
    auto *exp = new QToolButton(this);
    exp->setText(tr("Export all..."));
    connect(exp, &QToolButton::clicked, this, [this] { exportMacros(-1); });

    auto *bar = new QHBoxLayout;
    bar->addWidget(add);
    bar->addWidget(imp);
    bar->addWidget(exp);
    bar->addStretch();

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(6, 6, 6, 6);
    lay->addLayout(bar);
    lay->addWidget(scroll, 1);
    rebuild();
}

void MacroWidget::setRunEnabled(bool enabled)
{
    if (m_runEnabled == enabled)
        return;
    m_runEnabled = enabled;
    rebuild();
}

void MacroWidget::rebuild()
{
    while (QLayoutItem *item = m_gridLayout->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    qDeleteAll(m_actions);
    m_actions.clear();

    if (m_macros.isEmpty()) {
        auto *hint = new QLabel(tr("No macros yet. A macro is a button that sends a few lines of G-code, "
                                   "e.g. to park the machine or probe Z."),
                                m_grid);
        hint->setWordWrap(true);
        QPalette pal = hint->palette();
        pal.setColor(QPalette::WindowText, pal.color(QPalette::PlaceholderText));
        hint->setPalette(pal);
        m_gridLayout->addWidget(hint, 0, 0, 1, 2);
    }
    const int cols = 2;
    for (int i = 0; i < m_macros.size(); ++i) {
        const Macro &m = m_macros.at(i);
        auto *b = new QPushButton(m_grid);
        QString text = m.title.isEmpty() ? tr("(untitled)") : m.title;
        if (!m.shortcut.isEmpty())
            text += QStringLiteral("\n[%1]").arg(m.shortcut.toString(QKeySequence::NativeText));
        b->setText(text);
        b->setMinimumHeight(44);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        QString tip = m.tooltip;
        if (m.isGcode()) {
            const QString preview = m.gcode.section(QLatin1Char('\n'), 0, 9);
            tip += (tip.isEmpty() ? QString() : QStringLiteral("\n\n")) + preview;
        } else {
            tip = tr("JavaScript macro from OpenBuilds CONTROL - it can't be run by qt-cnc.");
        }
        b->setToolTip(tip.toHtmlEscaped().replace(QLatin1Char('\n'), QLatin1String("<br>")));
        // Buttons stay enabled so their context menu (edit, delete...) works
        // while disconnected; they are dimmed and ignore clicks instead.
        const bool runnable = m_runEnabled && m.isGcode();
        const QString hex = MacroFormat::colourHex(m.colour);
        const QString dim = palette().color(QPalette::PlaceholderText).name();
        if (!hex.isEmpty()) {
            const bool lightBg = m.colour == QLatin1String("yellow") || m.colour == QLatin1String("light");
            const QString fg = !runnable ? (lightBg ? QStringLiteral("#888") : QStringLiteral("rgba(255,255,255,0.5)"))
                                         : (lightBg ? QStringLiteral("black") : QStringLiteral("white"));
            b->setStyleSheet(QStringLiteral("QPushButton { background:%1; color:%2; border:1px solid rgba(0,0,0,0.25); "
                                            "border-radius:3px; padding:4px; }")
                                 .arg(hex, fg));
        } else if (!runnable) {
            b->setStyleSheet(QStringLiteral("QPushButton { color:%1; }").arg(dim));
        }
        if (!runnable && m.isGcode())
            b->setToolTip(tr("Connect to the controller to run macros (not available while a job is running).") + QStringLiteral("<br><br>") + b->toolTip());
        b->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(b, &QPushButton::clicked, this, [this, i] {
            if (m_runEnabled && i < m_macros.size() && m_macros.at(i).isGcode())
                emit runRequested(m_macros.at(i));
        });
        connect(b, &QWidget::customContextMenuRequested, this, [this, i, b](const QPoint &p) { showMenu(i, b->mapToGlobal(p)); });
        m_gridLayout->addWidget(b, i / cols, i % cols);

        if (!m.shortcut.isEmpty() && m.isGcode()) {
            auto *a = new QAction(m.title, m_shortcutHost);
            a->setShortcut(m.shortcut);
            a->setShortcutContext(Qt::WindowShortcut);
            connect(a, &QAction::triggered, this, [this, i] {
                if (m_runEnabled && i < m_macros.size())
                    emit runRequested(m_macros.at(i));
            });
            m_shortcutHost->addAction(a);
            m_actions << a;
        }
    }
    m_gridLayout->setRowStretch(int(m_macros.size() + cols - 1) / cols + 1, 1);
}

void MacroWidget::save()
{
    QJsonArray arr;
    for (const Macro &m : std::as_const(m_macros))
        arr.append(m.toJson());
    QSettings().setValue(kSettingsKey, QJsonDocument(arr).toJson(QJsonDocument::Compact));
    rebuild();
}

void MacroWidget::showMenu(int index, const QPoint &globalPos)
{
    QMenu menu(this);
    QAction *run = menu.addAction(tr("Run"));
    run->setEnabled(m_runEnabled && m_macros.at(index).isGcode());
    QAction *edit = menu.addAction(tr("Edit..."));
    QAction *dup = menu.addAction(tr("Duplicate"));
    menu.addSeparator();
    QAction *left = menu.addAction(tr("Move earlier"));
    left->setEnabled(index > 0);
    QAction *right = menu.addAction(tr("Move later"));
    right->setEnabled(index < m_macros.size() - 1);
    menu.addSeparator();
    QAction *exp = menu.addAction(tr("Export..."));
    QAction *del = menu.addAction(tr("Delete..."));
    QAction *chosen = menu.exec(globalPos);
    if (!chosen)
        return;
    if (chosen == run)
        emit runRequested(m_macros.at(index));
    else if (chosen == edit)
        editMacro(index);
    else if (chosen == dup) {
        Macro m = m_macros.at(index);
        m.title += tr(" (copy)");
        m.shortcut = {};
        m_macros.insert(index + 1, m);
        save();
    } else if (chosen == left) {
        m_macros.swapItemsAt(index, index - 1);
        save();
    } else if (chosen == right) {
        m_macros.swapItemsAt(index, index + 1);
        save();
    } else if (chosen == exp) {
        exportMacros(index);
    } else if (chosen == del) {
        if (QMessageBox::question(this, tr("Delete macro"), tr("Delete the macro \"%1\"?").arg(m_macros.at(index).title))
            == QMessageBox::Yes) {
            m_macros.removeAt(index);
            save();
        }
    }
}

void MacroWidget::editMacro(int index)
{
    Macro m;
    QVector<Macro> others = m_macros;
    if (index >= 0) {
        m = m_macros.at(index);
        others.removeAt(index);
    }
    MacroDialog dlg(m, m_shortcuts, others, this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    if (index >= 0)
        m_macros[index] = dlg.macro();
    else
        m_macros.append(dlg.macro());
    save();
}

void MacroWidget::importMacros()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Import macros"), QString(), tr("Macros (*.json);;All files (*)"));
    if (path.isEmpty())
        return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, tr("Import macros"), f.errorString());
        return;
    }
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (doc.isNull()) {
        QMessageBox::warning(this, tr("Import macros"), tr("Not a valid macro file: %1").arg(err.errorString()));
        return;
    }
    QJsonArray arr = doc.isArray() ? doc.array() : QJsonArray{doc.object()};
    int added = 0, skipped = 0, js = 0;
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        if (!o.contains(QStringLiteral("title"))) {
            ++skipped;
            continue;
        }
        Macro m = Macro::fromJson(o);
        if (!m.shortcut.isEmpty() && !m_shortcuts->conflict(m.shortcut, QString()).isEmpty())
            m.shortcut = {}; // don't import a clashing shortcut
        if (!m.isGcode())
            ++js;
        m_macros.append(m);
        ++added;
    }
    save();
    QString msg = tr("Imported %n macro(s).", nullptr, added);
    if (skipped)
        msg += QLatin1Char(' ') + tr("%n entry(s) were not macros and were skipped.", nullptr, skipped);
    if (js)
        msg += QLatin1Char(' ') + tr("%n JavaScript macro(s) can't be run by qt-cnc; they are kept so they can be exported again.", nullptr, js);
    QMessageBox::information(this, tr("Import macros"), msg);
}

void MacroWidget::exportMacros(int index)
{
    if (m_macros.isEmpty())
        return;
    const QString suggested = index >= 0 ? QStringLiteral("control-macro-backup-%1.json").arg(m_macros.at(index).title)
                                         : QStringLiteral("qt-cnc-macros.json");
    const QString path = QFileDialog::getSaveFileName(this, tr("Export macros"), suggested, tr("Macros (*.json)"));
    if (path.isEmpty())
        return;
    QJsonDocument doc;
    if (index >= 0) {
        doc = QJsonDocument(m_macros.at(index).toJson()); // a single object, like OpenBuilds
    } else {
        QJsonArray arr;
        for (const Macro &m : std::as_const(m_macros))
            arr.append(m.toJson());
        doc = QJsonDocument(arr);
    }
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(doc.toJson()) < 0)
        QMessageBox::warning(this, tr("Export macros"), f.errorString());
}

// ---------------------------------------------------------------------------

MacroDialog::MacroDialog(const Macro &macro, Shortcuts *shortcuts, const QVector<Macro> &others, QWidget *parent)
    : QDialog(parent)
    , m_macro(macro)
    , m_shortcuts(shortcuts)
    , m_others(others)
{
    setWindowTitle(macro.title.isEmpty() ? tr("New Macro") : tr("Edit Macro"));
    resize(520, 480);

    m_title = new QLineEdit(macro.title, this);
    m_tooltip = new QLineEdit(macro.tooltip, this);
    m_colour = new QComboBox(this);
    for (const ColourClass &c : kColours) {
        QPixmap px(14, 14);
        px.fill(QColor(QString::fromLatin1(c.hex).isEmpty() ? palette().color(QPalette::Button) : QColor(QString::fromLatin1(c.hex))));
        m_colour->addItem(QIcon(px), tr(c.label), QString::fromLatin1(c.cls));
    }
    m_colour->setCurrentIndex(std::max(0, m_colour->findData(macro.colour)));
    m_key = new QKeySequenceEdit(macro.shortcut, this);
    m_key->setMaximumSequenceLength(1);
    m_key->setClearButtonEnabled(true);

    m_code = new QPlainTextEdit(this);
    m_code->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_code->setPlaceholderText(tr("G-code, one command per line, e.g.\nG21 G90\nG53 G0 Z-5\nG0 X0 Y0"));
    if (macro.isGcode()) {
        m_code->setPlainText(macro.gcode);
    } else {
        m_code->setPlainText(macro.javascript);
        m_code->setReadOnly(true);
    }

    auto *form = new QFormLayout;
    form->addRow(tr("Label:"), m_title);
    form->addRow(tr("Tooltip:"), m_tooltip);
    form->addRow(tr("Colour:"), m_colour);
    form->addRow(tr("Shortcut:"), m_key);

    auto *lay = new QVBoxLayout(this);
    lay->addLayout(form);
    if (!macro.isGcode()) {
        auto *warn = new QLabel(tr("This is a JavaScript macro from OpenBuilds CONTROL. qt-cnc only runs G-code macros; "
                                   "it is kept so it can be exported again."),
                                this);
        warn->setWordWrap(true);
        lay->addWidget(warn);
    } else {
        lay->addWidget(new QLabel(tr("G-code (runs like a small job: stops on an error or alarm):"), this));
    }
    lay->addWidget(m_code, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    lay->addWidget(buttons);
}

Macro MacroDialog::macro() const
{
    Macro m = m_macro;
    m.title = m_title->text().trimmed();
    m.tooltip = m_tooltip->text().trimmed();
    m.colour = m_colour->currentData().toString();
    m.shortcut = m_key->keySequence();
    if (m.isGcode())
        m.gcode = m_code->toPlainText();
    return m;
}

void MacroDialog::accept()
{
    const Macro m = macro();
    if (m.title.isEmpty()) {
        QMessageBox::warning(this, windowTitle(), tr("Give the macro a label."));
        return;
    }
    if (!m.shortcut.isEmpty()) {
        QString usedBy;
        for (const Shortcuts::Def &d : Shortcuts::definitions()) {
            if (m_shortcuts->key(d.id) == m.shortcut)
                usedBy = d.label;
        }
        for (const Macro &o : std::as_const(m_others)) {
            if (o.shortcut == m.shortcut)
                usedBy = tr("macro \"%1\"").arg(o.title);
        }
        if (!usedBy.isEmpty()) {
            QMessageBox::warning(this, windowTitle(),
                                 tr("%1 is already used by %2.").arg(m.shortcut.toString(QKeySequence::NativeText), usedBy));
            return;
        }
    }
    QDialog::accept();
}
