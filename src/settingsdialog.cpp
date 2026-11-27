#include "settingsdialog.h"

#include "grblcontroller.h"
#include "grblstrings.h"
#include "settingsdata.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QDoubleValidator>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QSplitter>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <cmath>

namespace {

enum Column { ColId, ColName, ColValue, ColUnit, ColUtil };

QHash<int, QString> parseValues(const QStringList &lines)
{
    static const QRegularExpression re(QStringLiteral("^\\$(\\d+)=(.*)$"));
    QHash<int, QString> out;
    for (const QString &l : lines) {
        const auto m = re.match(l);
        if (m.hasMatch())
            out.insert(m.captured(1).toInt(), m.captured(2).trimmed());
    }
    return out;
}

// Groups for classic Grbl, which doesn't report any.
QString classicGroup(int id)
{
    if (id < 10)
        return QObject::tr("Stepper and signal polarity");
    if (id < 20)
        return QObject::tr("Reporting and motion");
    if (id < 30)
        return QObject::tr("Limits and homing");
    if (id < 40)
        return QObject::tr("Spindle and laser");
    if (id >= 100 && id < 110)
        return QObject::tr("Steps per mm");
    if (id >= 110 && id < 120)
        return QObject::tr("Maximum rate");
    if (id >= 120 && id < 130)
        return QObject::tr("Acceleration");
    if (id >= 130 && id < 140)
        return QObject::tr("Maximum travel");
    return QObject::tr("Other");
}

QString fmtNum(double v, int decimals = 3)
{
    QString s = QString::number(v, 'f', decimals);
    if (s.contains(QLatin1Char('.'))) {
        while (s.endsWith(QLatin1Char('0')))
            s.chop(1);
        if (s.endsWith(QLatin1Char('.')))
            s.chop(1);
    }
    return s;
}

} // namespace

SettingsDialog::SettingsDialog(GrblController *ctl, QWidget *parent)
    : QDialog(parent)
    , m_ctl(ctl)
{
    setWindowTitle(tr("Controller Settings"));
    resize(1100, 760);

    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(tr("Search settings (number, name or description)"));
    m_search->setClearButtonEnabled(true);
    connect(m_search, &QLineEdit::textChanged, this, &SettingsDialog::filter);

    m_reload = new QPushButton(tr("Reload"), this);
    connect(m_reload, &QPushButton::clicked, this, &SettingsDialog::reload);

    m_more = new QPushButton(tr("More"), this);
    auto *menu = new QMenu(m_more);
    menu->addAction(tr("Back up to file..."), this, &SettingsDialog::backup);
    menu->addAction(tr("Restore from file..."), this, &SettingsDialog::restore);
    QMenu *profiles = menu->addMenu(tr("Load OpenBuilds machine profile"));
    QMenu *legacy = nullptr;
    const auto &list = SettingsData::machineProfiles();
    for (int i = 0; i < int(list.size()); ++i) {
        QMenu *target = profiles;
        if (list[i].legacy) {
            if (!legacy)
                legacy = new QMenu(tr("Older machines"), profiles);
            target = legacy;
        }
        target->addAction(QString::fromUtf8(list[i].name), this, [this, i] { applyProfile(i); });
    }
    if (legacy)
        profiles->addMenu(legacy);
    menu->addSeparator();
    menu->addAction(tr("Restore default settings ($RST=$)..."), this,
                    [this] { resetSettings(QStringLiteral("$RST=$"), tr("all settings to the firmware defaults")); });
    menu->addAction(tr("Clear work offsets ($RST=#)..."), this,
                    [this] { resetSettings(QStringLiteral("$RST=#"), tr("the G54-G59 work offsets, G28/G30 positions and tool offsets")); });
    menu->addAction(tr("Reset everything ($RST=*)..."), this,
                    [this] { resetSettings(QStringLiteral("$RST=*"), tr("all settings, work offsets and startup blocks")); });
    m_more->setMenu(menu);

    auto *top = new QHBoxLayout;
    top->addWidget(m_search, 1);
    top->addWidget(m_reload);
    top->addWidget(m_more);

    m_tree = new QTreeWidget(this);
    m_tree->setColumnCount(5);
    m_tree->setHeaderLabels({tr("$"), tr("Setting"), tr("Value"), tr("Unit"), QString()});
    m_tree->setRootIsDecorated(true);
    m_tree->setUniformRowHeights(false);
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tree->header()->setSectionResizeMode(ColName, QHeaderView::Stretch);
    m_tree->header()->setStretchLastSection(false);
    m_tree->setColumnWidth(ColId, 100);
    m_tree->setColumnWidth(ColValue, 400);
    m_tree->setColumnWidth(ColUnit, 110);
    m_tree->setColumnWidth(ColUtil, 90);
    connect(m_tree, &QTreeWidget::currentItemChanged, this, &SettingsDialog::showDescription);

    m_desc = new QTextBrowser(this);
    m_desc->setOpenExternalLinks(true);

    auto *split = new QSplitter(Qt::Vertical, this);
    split->addWidget(m_tree);
    split->addWidget(m_desc);
    split->setStretchFactor(0, 4);
    split->setStretchFactor(1, 1);

    m_status = new QLabel(this);
    m_discard = new QPushButton(tr("Discard changes"), this);
    connect(m_discard, &QPushButton::clicked, this, &SettingsDialog::discardChanges);
    m_write = new QPushButton(tr("Write changes"), this);
    m_write->setDefault(true);
    connect(m_write, &QPushButton::clicked, this, &SettingsDialog::writeChanges);
    auto *close = new QPushButton(tr("Close"), this);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);

    auto *bottom = new QHBoxLayout;
    bottom->addWidget(m_status, 1);
    bottom->addWidget(m_discard);
    bottom->addWidget(m_write);
    bottom->addWidget(close);

    auto *lay = new QVBoxLayout(this);
    lay->addLayout(top);
    lay->addWidget(split, 1);
    lay->addLayout(bottom);

    connect(m_ctl, &GrblController::connectionChanged, this, [this] { updateChanged(); });
    connect(m_ctl, &GrblController::jobStateChanged, this, [this] { updateChanged(); });
    QTimer::singleShot(0, this, &SettingsDialog::reload);
}

bool SettingsDialog::machineReady(QString *why) const
{
    QString reason;
    if (!m_ctl->isReady())
        reason = tr("Not connected");
    else if (m_ctl->jobState() != GrblController::JobState::Idle)
        reason = tr("A job is running");
    else if (m_ctl->status().state != QLatin1String("Idle") && m_ctl->status().state != QLatin1String("Alarm"))
        reason = tr("The machine must be Idle (it is %1)").arg(m_ctl->status().state);
    if (why)
        *why = reason;
    return reason.isEmpty();
}

void SettingsDialog::setBusy(bool busy, const QString &text)
{
    m_busy = busy;
    m_reload->setEnabled(!busy);
    m_more->setEnabled(!busy);
    if (!text.isEmpty())
        m_status->setText(text);
    updateChanged();
}

void SettingsDialog::reload()
{
    QString why;
    if (!machineReady(&why)) {
        m_status->setText(tr("Can't read settings: %1").arg(why));
        return;
    }
    setBusy(true, tr("Reading settings..."));
    const bool hal = m_ctl->firmware().platform == QLatin1String("grblHAL");
    auto readValues = [this](QVector<SettingDef> defs, QVector<SettingGroup> groups) {
        m_ctl->query(QStringLiteral("$$"), this, [this, defs, groups](bool ok, int code, const QStringList &lines) {
            if (!ok) {
                setBusy(false, tr("Reading settings failed: %1").arg(code > 0 ? GrblStrings::error(code) : tr("no reply")));
                return;
            }
            m_values = parseValues(lines);
            loadValues(defs, groups);
        });
    };
    if (!hal) {
        m_selfDescribed = false;
        readValues({}, {});
        return;
    }
    // grblHAL describes its settings: $ES (definitions), $EG (groups), $ESH (help).
    m_ctl->query(QStringLiteral("$ES"), this, [this, readValues](bool ok, int, const QStringList &es) {
        const QVector<SettingDef> defs = ok ? SettingsModel::parseSettingDefs(es) : QVector<SettingDef>{};
        if (defs.isEmpty()) {
            m_selfDescribed = false;
            readValues({}, {});
            return;
        }
        m_ctl->query(QStringLiteral("$EG"), this, [this, defs, readValues](bool, int, const QStringList &eg) {
            const QVector<SettingGroup> groups = SettingsModel::parseSettingGroups(eg);
            m_ctl->query(QStringLiteral("$ESH"), this, [this, defs, groups, readValues](bool, int, const QStringList &esh) {
                QVector<SettingDef> withHelp = defs;
                SettingsModel::applySettingHelp(withHelp, esh);
                m_selfDescribed = true;
                readValues(withHelp, groups);
            });
        });
    });
}

void SettingsDialog::loadValues(const QVector<SettingDef> &defsIn, const QVector<SettingGroup> &groups)
{
    QVector<SettingDef> defs = defsIn;
    // Anything in $$ without a definition gets the generic (OpenBuilds) one.
    QList<int> missing;
    QSet<int> described;
    for (const SettingDef &d : defs)
        described.insert(d.id);
    for (auto it = m_values.cbegin(); it != m_values.cend(); ++it) {
        if (!described.contains(it.key()))
            missing << it.key();
    }
    const QVector<SettingDef> extra = SettingsModel::fallbackDefs(missing, m_ctl->firmware().axisLetters);
    for (SettingDef d : extra) {
        if (m_selfDescribed)
            d.group = -1; // "Other"
        defs.append(d);
    }
    // Only settings the controller actually has.
    QVector<SettingDef> present;
    for (const SettingDef &d : std::as_const(defs)) {
        if (m_values.contains(d.id))
            present.append(d);
    }
    std::sort(present.begin(), present.end(), [](const SettingDef &a, const SettingDef &b) { return a.id < b.id; });
    build(present, groups);
    setBusy(false, tr("%n setting(s) read from the controller", nullptr, int(present.size())));
}

void SettingsDialog::build(const QVector<SettingDef> &defs, const QVector<SettingGroup> &groups)
{
    const int keepId = m_tree->currentItem() ? m_tree->currentItem()->data(ColId, Qt::UserRole).toInt() : -1;
    m_tree->clear();
    m_rows.clear();
    m_rowIndex.clear();

    QHash<int, QString> groupNames;
    for (const SettingGroup &g : groups)
        groupNames.insert(g.id, g.name);

    QHash<QString, QTreeWidgetItem *> groupItems;
    auto groupItem = [&](const QString &name) {
        QTreeWidgetItem *&gi = groupItems[name];
        if (!gi) {
            gi = new QTreeWidgetItem(m_tree, {name});
            gi->setFirstColumnSpanned(true);
            QFont f = gi->font(0);
            f.setBold(true);
            gi->setFont(0, f);
            gi->setFlags(Qt::ItemIsEnabled);
            gi->setData(ColId, Qt::UserRole, -1);
        }
        return gi;
    };

    m_rows.reserve(defs.size());
    for (const SettingDef &d : defs) {
        QString g;
        if (m_selfDescribed)
            g = d.group >= 0 ? groupNames.value(d.group, tr("Other")) : tr("Other");
        else
            g = classicGroup(d.id);
        auto *item = new QTreeWidgetItem(groupItem(g));
        item->setText(ColId, QStringLiteral("$%1").arg(d.id));
        item->setText(ColName, d.name);
        item->setText(ColUnit, d.unit);
        item->setData(ColId, Qt::UserRole, d.id);
        item->setToolTip(ColName, d.description.left(400));
        m_rows.append({d, item, nullptr});
        m_rowIndex.insert(d.id, int(m_rows.size()) - 1);
    }
    for (Row &r : m_rows) {
        r.editor = makeEditor(r);
        m_tree->setItemWidget(r.item, ColValue, r.editor);
        r.item->setSizeHint(ColValue, r.editor->sizeHint());
        setEditorValue(r, m_values.value(r.def.id));
        if (r.def.id >= 100 && r.def.id <= 103) {
            auto *cal = new QToolButton(m_tree);
            cal->setText(tr("Calibrate..."));
            cal->setToolTip(tr("Work out steps/mm from the drive train, or from a measured move"));
            const int axis = r.def.id - 100;
            connect(cal, &QToolButton::clicked, this, [this, axis] { calibrate(axis); });
            m_tree->setItemWidget(r.item, ColUtil, cal);
        }
    }
    m_tree->expandAll();
    if (keepId >= 0 && m_rowIndex.contains(keepId))
        m_tree->setCurrentItem(m_rows.at(m_rowIndex.value(keepId)).item);
    filter(m_search->text());
    updateChanged();
}

QWidget *SettingsDialog::makeEditor(Row &row)
{
    using T = SettingDef::Type;
    const SettingDef &d = row.def;
    auto changed = [this] { updateChanged(); };

    switch (d.type) {
    case T::Bool: {
        auto *cb = new QCheckBox(tr("Enabled"), m_tree);
        connect(cb, &QCheckBox::toggled, this, changed);
        return cb;
    }
    case T::Bitfield:
    case T::XBitfield:
    case T::AxisMask: {
        auto *w = new QWidget(m_tree);
        auto *g = new QGridLayout(w);
        g->setContentsMargins(2, 2, 2, 2);
        g->setHorizontalSpacing(10);
        g->setVerticalSpacing(2);
        const QStringList labels = d.type == T::AxisMask ? SettingsModel::axisLabels(m_ctl->firmware().axisLetters) : d.labels;
        qsizetype longest = 0;
        for (const QString &l : labels)
            longest = std::max(longest, l.size());
        const int cols = d.type == T::AxisMask ? int(std::max<qsizetype>(1, labels.size()))
            : longest > 20                     ? 1
            : labels.size() <= 3               ? int(labels.size())
                                               : 2;
        int shown = 0;
        QList<QCheckBox *> boxes;
        for (int bit = 0; bit < labels.size(); ++bit) {
            auto *cb = new QCheckBox(labels.at(bit), w);
            cb->setProperty("bit", bit);
            boxes << cb;
            if (labels.at(bit) == QLatin1String("N/A") || labels.at(bit).isEmpty()) {
                cb->hide(); // reserved bit: keep its value but don't offer it
                continue;
            }
            g->addWidget(cb, shown / std::max(1, cols), shown % std::max(1, cols));
            ++shown;
            connect(cb, &QCheckBox::toggled, this, changed);
        }
        if (d.type == T::XBitfield && !boxes.isEmpty()) {
            // Bit 0 enables the feature; the other bits only matter when it is on.
            QCheckBox *enable = boxes.first();
            auto sync = [boxes, enable] {
                for (int i = 1; i < boxes.size(); ++i)
                    boxes.at(i)->setEnabled(enable->isChecked());
            };
            connect(enable, &QCheckBox::toggled, w, sync);
            sync();
        }
        return w;
    }
    case T::Radio: {
        auto *cb = new QComboBox(m_tree);
        for (int i = 0; i < d.labels.size(); ++i)
            cb->addItem(d.labels.at(i), i);
        connect(cb, &QComboBox::currentIndexChanged, this, changed);
        return cb;
    }
    default: {
        auto *le = new QLineEdit(m_tree);
        if (d.type == T::Password)
            le->setEchoMode(QLineEdit::PasswordEchoOnEdit);
        if (d.type == T::Decimal || d.type == T::Integer) {
            le->setAlignment(Qt::AlignRight);
            le->setMaximumWidth(160);
        }
        connect(le, &QLineEdit::textChanged, this, changed);
        return le;
    }
    }
}

QString SettingsDialog::editorValue(const Row &row) const
{
    using T = SettingDef::Type;
    switch (row.def.type) {
    case T::Bool:
        return static_cast<QCheckBox *>(row.editor)->isChecked() ? QStringLiteral("1") : QStringLiteral("0");
    case T::Bitfield:
    case T::XBitfield:
    case T::AxisMask: {
        // Start from the stored value so bits we don't show are preserved.
        qint64 v = m_values.value(row.def.id).toLongLong();
        const auto boxes = row.editor->findChildren<QCheckBox *>();
        for (QCheckBox *cb : boxes) {
            const int bit = cb->property("bit").toInt();
            if (cb->isChecked())
                v |= (qint64(1) << bit);
            else
                v &= ~(qint64(1) << bit);
        }
        return QString::number(v);
    }
    case T::Radio:
        return QString::number(static_cast<QComboBox *>(row.editor)->currentIndex());
    default:
        return static_cast<QLineEdit *>(row.editor)->text().trimmed();
    }
}

void SettingsDialog::setEditorValue(Row &row, const QString &value)
{
    using T = SettingDef::Type;
    const QSignalBlocker block(row.editor);
    switch (row.def.type) {
    case T::Bool:
        static_cast<QCheckBox *>(row.editor)->setChecked(value.toDouble() != 0);
        break;
    case T::Bitfield:
    case T::XBitfield:
    case T::AxisMask: {
        const qint64 v = value.toLongLong();
        const auto boxes = row.editor->findChildren<QCheckBox *>();
        for (QCheckBox *cb : boxes) {
            const QSignalBlocker b(cb);
            cb->setChecked(v & (qint64(1) << cb->property("bit").toInt()));
        }
        if (row.def.type == T::XBitfield && !boxes.isEmpty()) {
            for (int i = 1; i < boxes.size(); ++i)
                boxes.at(i)->setEnabled(boxes.first()->isChecked());
        }
        break;
    }
    case T::Radio: {
        auto *cb = static_cast<QComboBox *>(row.editor);
        const int idx = value.toInt();
        if (idx >= cb->count()) // value outside the list: show it anyway
            for (int i = cb->count(); i <= idx; ++i)
                cb->addItem(tr("Option %1").arg(i), i);
        cb->setCurrentIndex(idx);
        break;
    }
    default:
        static_cast<QLineEdit *>(row.editor)->setText(value);
        break;
    }
}

void SettingsDialog::setPendingValue(int id, const QString &value)
{
    if (!m_rowIndex.contains(id))
        return;
    setEditorValue(m_rows[m_rowIndex.value(id)], value);
    updateChanged();
}

void SettingsDialog::updateChanged()
{
    int changed = 0;
    const QColor hl = QColor(250, 204, 21, 70);
    for (Row &r : m_rows) {
        const bool diff = !SettingsModel::sameValue(editorValue(r), m_values.value(r.def.id));
        changed += diff;
        QFont f = r.item->font(ColName);
        if (f.bold() != diff) {
            f.setBold(diff);
            r.item->setFont(ColId, f);
            r.item->setFont(ColName, f);
            for (int c : {ColId, ColName, ColUnit})
                r.item->setBackground(c, diff ? QBrush(hl) : QBrush());
        }
    }
    const bool ready = machineReady();
    m_write->setEnabled(changed > 0 && ready && !m_busy);
    m_discard->setEnabled(changed > 0 && !m_busy);
    m_write->setText(changed > 0 ? tr("Write %n change(s)", nullptr, changed) : tr("Write changes"));
    m_reload->setEnabled(!m_busy && ready);
}

void SettingsDialog::filter(const QString &text)
{
    const QString t = text.trimmed();
    for (int g = 0; g < m_tree->topLevelItemCount(); ++g) {
        QTreeWidgetItem *gi = m_tree->topLevelItem(g);
        int visible = 0;
        for (int i = 0; i < gi->childCount(); ++i) {
            QTreeWidgetItem *it = gi->child(i);
            const int id = it->data(ColId, Qt::UserRole).toInt();
            const Row &r = m_rows.at(m_rowIndex.value(id));
            const bool match = t.isEmpty() || it->text(ColId).contains(t, Qt::CaseInsensitive)
                || r.def.name.contains(t, Qt::CaseInsensitive) || r.def.description.contains(t, Qt::CaseInsensitive)
                || QString::number(id) == t;
            it->setHidden(!match);
            visible += match;
        }
        gi->setHidden(visible == 0);
    }
}

void SettingsDialog::showDescription()
{
    QTreeWidgetItem *it = m_tree->currentItem();
    const int id = it ? it->data(ColId, Qt::UserRole).toInt() : -1;
    if (id < 0 || !m_rowIndex.contains(id)) {
        m_desc->clear();
        return;
    }
    const SettingDef &d = m_rows.at(m_rowIndex.value(id)).def;
    QString html = QStringLiteral("<b>$%1 &ndash; %2</b>").arg(id).arg(d.name.toHtmlEscaped());
    QStringList facts;
    if (!d.unit.isEmpty())
        facts << tr("Unit: %1").arg(d.unit.toHtmlEscaped());
    if (!d.min.isEmpty())
        facts << tr("Min: %1").arg(d.min.toHtmlEscaped());
    if (!d.max.isEmpty() && d.isNumeric())
        facts << tr("Max: %1").arg(d.max.toHtmlEscaped());
    if (d.rebootRequired)
        facts << tr("<b>takes effect after a controller restart</b>");
    facts << tr("Value on controller: %1").arg(m_values.value(id).toHtmlEscaped());
    html += QStringLiteral("<br><small>%1</small>").arg(facts.join(QStringLiteral(" &middot; ")));
    if (!d.description.isEmpty())
        html += QStringLiteral("<p>%1</p>").arg(d.description.toHtmlEscaped().replace(QLatin1Char('\n'), QLatin1String("<br>")));
    m_desc->setHtml(html);
}

void SettingsDialog::writeChanges()
{
    QString why;
    if (!machineReady(&why)) {
        QMessageBox::warning(this, windowTitle(), tr("Can't write settings: %1.").arg(why));
        return;
    }
    QList<QPair<int, QString>> todo;
    QStringList summary, problems;
    for (const Row &r : std::as_const(m_rows)) {
        const QString v = editorValue(r);
        if (SettingsModel::sameValue(v, m_values.value(r.def.id)))
            continue;
        const QString err = SettingsModel::validate(r.def, v);
        if (!err.isEmpty())
            problems << QStringLiteral("$%1 %2: %3").arg(r.def.id).arg(r.def.name, err);
        const bool secret = r.def.type == SettingDef::Type::Password;
        summary << QStringLiteral("$%1 %2: %3 → %4")
                       .arg(r.def.id)
                       .arg(r.def.name, secret ? QStringLiteral("***") : m_values.value(r.def.id), secret ? QStringLiteral("***") : v);
        todo.append({r.def.id, v});
    }
    if (todo.isEmpty())
        return;
    if (!problems.isEmpty()) {
        QMessageBox::warning(this, windowTitle(), tr("Please correct these values first:\n\n%1").arg(problems.join(QLatin1Char('\n'))));
        return;
    }
    QString text = tr("Write these settings to the controller?\n\n%1").arg(summary.join(QLatin1Char('\n')));
    for (const auto &[id, v] : std::as_const(todo)) {
        if (id == 13 && v.toDouble() != 0)
            text += tr("\n\nWarning: $13=1 makes the controller report positions in inches; qt-cnc expects millimetres.");
    }
    if (QMessageBox::question(this, windowTitle(), text) != QMessageBox::Yes)
        return;
    setBusy(true, tr("Writing settings..."));
    writeNext(todo, {}, false);
}

void SettingsDialog::writeNext(QList<QPair<int, QString>> todo, QStringList failed, bool needReboot)
{
    if (todo.isEmpty()) {
        // Read everything back: that is what the controller really has now.
        m_ctl->query(QStringLiteral("$$"), this, [this, failed, needReboot](bool ok, int, const QStringList &lines) {
            if (ok) {
                m_values = parseValues(lines);
                for (Row &r : m_rows)
                    setEditorValue(r, m_values.value(r.def.id));
            }
            setBusy(false, failed.isEmpty() ? tr("Settings written") : tr("Some settings were rejected"));
            showDescription();
            if (!failed.isEmpty()) {
                QMessageBox::warning(this, windowTitle(),
                                     tr("The controller rejected:\n\n%1").arg(failed.join(QLatin1Char('\n'))));
            }
            if (needReboot) {
                QMessageBox::information(this, windowTitle(),
                                         tr("Some of the changed settings only take effect after the controller "
                                            "has been restarted (power cycle or reset button)."));
            }
        });
        return;
    }
    const auto [id, value] = todo.takeFirst();
    const bool reboot = m_rowIndex.contains(id) && m_rows.at(m_rowIndex.value(id)).def.rebootRequired;
    m_ctl->query(QStringLiteral("$%1=%2").arg(id).arg(value), this,
                 [this, todo, failed, needReboot, id, value, reboot](bool ok, int code, const QStringList &) mutable {
                     if (!ok)
                         failed << QStringLiteral("$%1=%2: %3").arg(id).arg(value, code > 0 ? QStringLiteral("error:%1 %2").arg(code).arg(GrblStrings::error(code)) : tr("no reply"));
                     writeNext(todo, failed, needReboot || (ok && reboot));
                 });
}

void SettingsDialog::discardChanges()
{
    for (Row &r : m_rows)
        setEditorValue(r, m_values.value(r.def.id));
    updateChanged();
}

void SettingsDialog::backup()
{
    if (m_values.isEmpty())
        return;
    const FirmwareInfo &fw = m_ctl->firmware();
    const QString name = QStringLiteral("grbl-settings-backup-%1.txt").arg(QDate::currentDate().toString(QStringLiteral("yyyyMMdd")));
    const QString path = QFileDialog::getSaveFileName(this, tr("Back up settings"), name, tr("Settings (*.txt);;All files (*)"));
    if (path.isEmpty())
        return;
    QString out = QStringLiteral("; qt-cnc settings backup, %1\n; %2 %3 (%4)\n")
                      .arg(QDateTime::currentDateTime().toString(Qt::ISODate), fw.platform, fw.version, fw.date);
    QList<int> ids = m_values.keys();
    std::sort(ids.begin(), ids.end());
    for (int id : ids) {
        const QString title = m_rowIndex.contains(id) ? m_rows.at(m_rowIndex.value(id)).def.name : QString();
        out += QStringLiteral("$%1=%2").arg(id).arg(m_values.value(id));
        if (!title.isEmpty())
            out += QStringLiteral("  ;  %1").arg(title);
        out += QLatin1Char('\n');
    }
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text) || f.write(out.toUtf8()) < 0)
        QMessageBox::warning(this, windowTitle(), f.errorString());
    else
        m_status->setText(tr("Backed up %n setting(s) to %1", nullptr, int(ids.size())).arg(QFileInfo(path).fileName()));
}

void SettingsDialog::restore()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Restore settings"), QString(), tr("Settings (*.txt *.nc *.gcode);;All files (*)"));
    if (path.isEmpty())
        return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QMessageBox::warning(this, windowTitle(), f.errorString());
        return;
    }
    static const QRegularExpression re(QStringLiteral("^\\s*\\$(\\d+)\\s*=\\s*([^;(]*)"));
    int loaded = 0;
    QStringList unknown;
    const QStringList lines = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'));
    for (const QString &l : lines) {
        const auto m = re.match(l);
        if (!m.hasMatch())
            continue;
        const int id = m.captured(1).toInt();
        if (!m_rowIndex.contains(id)) {
            unknown << QStringLiteral("$%1").arg(id);
            continue;
        }
        setEditorValue(m_rows[m_rowIndex.value(id)], m.captured(2).trimmed());
        ++loaded;
    }
    updateChanged();
    QString msg = tr("Loaded %n value(s) from the file. Review the highlighted changes, then press Write to send them.", nullptr, loaded);
    if (!unknown.isEmpty())
        msg += QStringLiteral("\n\n") + tr("Not present on this controller (ignored): %1").arg(unknown.join(QStringLiteral(", ")));
    QMessageBox::information(this, windowTitle(), msg);
}

void SettingsDialog::applyProfile(int index)
{
    const SettingsData::MachineProfile &p = SettingsData::machineProfiles().at(index);
    const bool hal = m_ctl->firmware().platform == QLatin1String("grblHAL");
    int applied = 0;
    for (const auto &[id, value] : p.values) {
        if (!m_rowIndex.contains(id))
            continue;
        QString v = QString::fromUtf8(value);
        if (hal) {
            // OpenBuilds' adjustments for its grblHAL boards (fixGrblHALSettings).
            if (id == 10)
                v = QStringLiteral("511");
            else if (id == 5)
                v = QStringLiteral("7");
            else if (id == 6)
                v = QString::fromUtf8(p.id) == QLatin1String("leadmachine1010plasma") ? QStringLiteral("0") : QStringLiteral("1");
            else if (id == 4)
                v = QStringLiteral("0");
        } else if (id == 10 && v != QLatin1String("1")) {
            v = QStringLiteral("1");
        }
        setEditorValue(m_rows[m_rowIndex.value(id)], v);
        ++applied;
    }
    if (hal && QString::fromUtf8(p.id).startsWith(QLatin1String("acro"))) {
        if (m_rowIndex.contains(44))
            setEditorValue(m_rows[m_rowIndex.value(44)], QStringLiteral("3"));
        if (m_rowIndex.contains(45))
            setEditorValue(m_rows[m_rowIndex.value(45)], QStringLiteral("0"));
    }
    updateChanged();
    QMessageBox::information(this, windowTitle(),
                             tr("Loaded the %1 profile (%n setting(s)). Review the highlighted changes, then press Write to send them.",
                                nullptr, applied)
                                 .arg(QString::fromUtf8(p.name)));
}

void SettingsDialog::resetSettings(const QString &cmd, const QString &what)
{
    QString why;
    if (!machineReady(&why)) {
        QMessageBox::warning(this, windowTitle(), why);
        return;
    }
    if (QMessageBox::warning(this, windowTitle(),
                             tr("This resets %1 on the controller (%2). It can't be undone - back up your settings first "
                                "if you may need them.\n\nContinue?")
                                 .arg(what, cmd),
                             QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes)
        return;
    setBusy(true, tr("Resetting..."));
    m_ctl->query(cmd, this, [this, cmd](bool ok, int code, const QStringList &) {
        setBusy(false);
        if (!ok && code > 0) {
            QMessageBox::warning(this, windowTitle(), tr("%1 failed: error:%2 %3").arg(cmd).arg(code).arg(GrblStrings::error(code)));
            return;
        }
        // Some firmware restarts after a reset of its settings; give it a moment.
        QTimer::singleShot(1500, this, &SettingsDialog::reload);
    });
}

void SettingsDialog::calibrate(int axis)
{
    const int id = 100 + axis;
    if (!m_rowIndex.contains(id))
        return;
    const double current = editorValue(m_rows.at(m_rowIndex.value(id))).toDouble();
    CalibrationDialog dlg(m_ctl, axis, current, this);
    if (dlg.exec() == QDialog::Accepted && dlg.result() > 0)
        setPendingValue(id, fmtNum(dlg.result(), 3));
}

void SettingsDialog::reject()
{
    bool changed = false;
    for (const Row &r : std::as_const(m_rows))
        changed = changed || !SettingsModel::sameValue(editorValue(r), m_values.value(r.def.id));
    if (changed && QMessageBox::question(this, windowTitle(), tr("Discard the changes that haven't been written?")) != QMessageBox::Yes)
        return;
    QDialog::reject();
}

// ---------------------------------------------------------------------------

CalibrationDialog::CalibrationDialog(GrblController *ctl, int axis, double currentStepsPerMm, QWidget *parent)
    : QDialog(parent)
    , m_ctl(ctl)
    , m_axis(axis)
    , m_current(currentStepsPerMm)
{
    const QChar letter = QLatin1Char("XYZA"[axis]);
    setWindowTitle(tr("Calibrate %1 axis").arg(letter));
    auto *tabs = new QTabWidget(this);

    // --- Measured -----------------------------------------------------------
    auto *measure = new QWidget(tabs);
    auto *intro = new QLabel(tr("<ol><li>Mark the current position of the %1 carriage (a piece of tape and a pen).</li>"
                                "<li>Move it a known distance with the button below.</li>"
                                "<li>Measure how far it really moved and enter that distance.</li></ol>"
                                "Current setting: <b>%2 steps/mm</b>.")
                                 .arg(letter)
                                 .arg(fmtNum(currentStepsPerMm)),
                             measure);
    intro->setWordWrap(true);
    auto *dist = new QDoubleSpinBox(measure);
    dist->setRange(1, 2000);
    dist->setDecimals(1);
    dist->setSuffix(QStringLiteral(" mm"));
    dist->setValue(axis == 2 ? 50 : 100);
    auto *movePlus = new QPushButton(tr("Move %1+").arg(letter), measure);
    auto *moveMinus = new QPushButton(tr("Move %1-").arg(letter), measure);
    auto move = [this, dist, letter](int dir) {
        if (!m_ctl->isReady() || m_ctl->jobState() != GrblController::JobState::Idle)
            return;
        const double d = dir * dist->value();
        const double feed = std::min(1000.0, m_ctl->setting(110 + m_axis, 1000));
        m_ctl->sendCommand(QStringLiteral("$J=G91 G21 %1%2 F%3").arg(letter).arg(fmtNum(d)).arg(fmtNum(feed)));
    };
    connect(movePlus, &QPushButton::clicked, this, [move] { move(1); });
    connect(moveMinus, &QPushButton::clicked, this, [move] { move(-1); });
    auto *actual = new QDoubleSpinBox(measure);
    actual->setRange(0.1, 2000);
    actual->setDecimals(2);
    actual->setSuffix(QStringLiteral(" mm"));
    actual->setValue(dist->value());
    connect(dist, &QDoubleSpinBox::valueChanged, actual, &QDoubleSpinBox::setValue);
    auto *measuredResult = new QLabel(measure);
    auto *useMeasured = new QPushButton(tr("Use this value"), measure);

    auto updateMeasured = [this, dist, actual, measuredResult] {
        const double v = m_current * dist->value() / actual->value();
        measuredResult->setText(tr("New value: <b>%1 steps/mm</b>").arg(fmtNum(v)));
        measuredResult->setProperty("value", v);
    };
    connect(dist, &QDoubleSpinBox::valueChanged, this, updateMeasured);
    connect(actual, &QDoubleSpinBox::valueChanged, this, updateMeasured);
    updateMeasured();
    connect(useMeasured, &QPushButton::clicked, this, [this, measuredResult] {
        m_result = measuredResult->property("value").toDouble();
        accept();
    });

    auto *moveRow = new QHBoxLayout;
    moveRow->addWidget(dist);
    moveRow->addWidget(moveMinus);
    moveRow->addWidget(movePlus);
    auto *mf = new QFormLayout(measure);
    mf->addRow(intro);
    mf->addRow(tr("Distance:"), moveRow);
    mf->addRow(tr("Measured:"), actual);
    mf->addRow(measuredResult);
    mf->addRow(useMeasured);
    tabs->addTab(measure, tr("Measure"));

    // --- Calculated ---------------------------------------------------------
    auto *calc = new QWidget(tabs);
    auto *drive = new QComboBox(calc);
    drive->addItem(tr("Lead screw"));
    drive->addItem(tr("Belt and pulley"));
    auto *motor = new QComboBox(calc);
    motor->addItem(tr("200 (1.8°)"), 200);
    motor->addItem(tr("400 (0.9°)"), 400);
    auto *micro = new QComboBox(calc);
    for (int m : {1, 2, 4, 8, 16, 32, 64})
        micro->addItem(QString::number(m), m);
    micro->setCurrentText(QStringLiteral("8"));
    auto *pitch = new QDoubleSpinBox(calc);
    pitch->setRange(0.1, 100);
    pitch->setDecimals(3);
    pitch->setValue(8);
    pitch->setSuffix(QStringLiteral(" mm/rev"));
    auto *beltPitch = new QDoubleSpinBox(calc);
    beltPitch->setRange(0.5, 20);
    beltPitch->setDecimals(2);
    beltPitch->setValue(3);
    beltPitch->setSuffix(tr(" mm (GT2 = 2, GT3 = 3)"));
    auto *teeth = new QSpinBox(calc);
    teeth->setRange(8, 200);
    teeth->setValue(20);
    auto *calcResult = new QLabel(calc);
    auto *useCalc = new QPushButton(tr("Use this value"), calc);
    auto *cf = new QFormLayout(calc);
    cf->addRow(tr("Drive:"), drive);
    cf->addRow(tr("Motor steps/rev:"), motor);
    cf->addRow(tr("Microstepping:"), micro);
    cf->addRow(tr("Screw lead:"), pitch);
    cf->addRow(tr("Belt pitch:"), beltPitch);
    cf->addRow(tr("Pulley teeth:"), teeth);
    cf->addRow(calcResult);
    cf->addRow(useCalc);
    auto updateCalc = [=] {
        const bool belt = drive->currentIndex() == 1;
        cf->setRowVisible(pitch, !belt);
        cf->setRowVisible(beltPitch, belt);
        cf->setRowVisible(teeth, belt);
        const double steps = motor->currentData().toDouble() * micro->currentData().toDouble();
        const double v = belt ? steps / (beltPitch->value() * teeth->value()) : steps / pitch->value();
        calcResult->setText(tr("Steps/mm: <b>%1</b>").arg(fmtNum(v)));
        calcResult->setProperty("value", v);
    };
    connect(drive, &QComboBox::currentIndexChanged, this, updateCalc);
    connect(motor, &QComboBox::currentIndexChanged, this, updateCalc);
    connect(micro, &QComboBox::currentIndexChanged, this, updateCalc);
    connect(pitch, &QDoubleSpinBox::valueChanged, this, updateCalc);
    connect(beltPitch, &QDoubleSpinBox::valueChanged, this, updateCalc);
    connect(teeth, &QSpinBox::valueChanged, this, updateCalc);
    updateCalc();
    connect(useCalc, &QPushButton::clicked, this, [this, calcResult] {
        m_result = calcResult->property("value").toDouble();
        accept();
    });
    tabs->addTab(calc, tr("Calculate"));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *lay = new QVBoxLayout(this);
    lay->addWidget(tabs);
    lay->addWidget(new QLabel(tr("The new value is put into the editor; press Write changes to send it."), this));
    lay->addWidget(buttons);
}
