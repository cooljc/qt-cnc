#include "settingsmodel.h"

#include "settingsdata.h"

#include <QHostAddress>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace SettingsModel {

namespace {

QString body(const QString &line, const QString &prefix)
{
    // "[PREFIX:...]" -> "..."
    if (!line.startsWith(prefix) || !line.endsWith(QLatin1Char(']')))
        return {};
    return line.mid(prefix.size(), line.size() - prefix.size() - 1);
}

QStringList splitLabels(const QString &format)
{
    QStringList out = format.split(QLatin1Char(','));
    for (QString &s : out)
        s = s.trimmed();
    return out;
}

} // namespace

QVector<SettingDef> parseSettingDefs(const QStringList &lines)
{
    QVector<SettingDef> out;
    for (const QString &line : lines) {
        const QString b = body(line, QStringLiteral("[SETTING:"));
        if (b.isEmpty())
            continue;
        const QStringList f = b.split(QLatin1Char('|'));
        if (f.size() < 8)
            continue;
        SettingDef d;
        bool ok = false;
        d.id = f.at(0).toInt(&ok);
        if (!ok)
            continue;
        d.group = f.at(1).toInt();
        d.name = f.at(2);
        d.unit = f.at(3);
        const int t = f.at(4).toInt();
        d.type = (t >= 0 && t <= int(SettingDef::Type::IPv4)) ? SettingDef::Type(t) : SettingDef::Type::String;
        d.format = f.at(5);
        d.min = f.at(6);
        d.max = f.at(7);
        d.rebootRequired = f.value(8) == QLatin1String("1");
        d.allowNull = f.value(9) == QLatin1String("1");
        if (d.type == SettingDef::Type::Bitfield || d.type == SettingDef::Type::XBitfield || d.type == SettingDef::Type::Radio)
            d.labels = splitLabels(d.format);
        out.append(d);
    }
    return out;
}

QVector<SettingGroup> parseSettingGroups(const QStringList &lines)
{
    QVector<SettingGroup> out;
    for (const QString &line : lines) {
        const QString b = body(line, QStringLiteral("[SETTINGGROUP:"));
        if (b.isEmpty())
            continue;
        const QStringList f = b.split(QLatin1Char('|'));
        if (f.size() < 3)
            continue;
        out.append({f.at(0).toInt(), f.at(1).toInt(), f.at(2)});
    }
    return out;
}

void applySettingHelp(QVector<SettingDef> &defs, const QStringList &lines)
{
    QHash<int, QString> help;
    for (const QString &line : lines) {
        const QStringList f = line.split(QLatin1Char('\t'));
        bool ok = false;
        const int id = f.value(0).toInt(&ok);
        if (!ok || f.size() < 6)
            continue;
        QString d = f.at(5);
        d.replace(QLatin1String("\\n"), QLatin1String("\n"));
        help.insert(id, d.trimmed());
    }
    for (SettingDef &d : defs) {
        const QString h = help.value(d.id);
        if (!h.isEmpty())
            d.description = h;
    }
}

QStringList axisLabels(const QString &axisLetters)
{
    const QString letters = axisLetters.isEmpty() ? QStringLiteral("XYZ") : axisLetters;
    QStringList out;
    for (const QChar c : letters)
        out << QString(c);
    return out;
}

QVector<SettingDef> fallbackDefs(const QList<int> &ids, const QString &axisLetters)
{
    QHash<int, const SettingsData::SettingInfo *> known;
    for (const auto &k : SettingsData::knownSettings())
        known.insert(k.number, &k);

    QVector<SettingDef> out;
    QList<int> sorted = ids;
    std::sort(sorted.begin(), sorted.end());
    for (int id : sorted) {
        SettingDef d;
        d.id = id;
        d.type = SettingDef::Type::Decimal;
        if (const auto *k = known.value(id)) {
            d.name = QString::fromUtf8(k->title);
            d.unit = QString::fromUtf8(k->unit);
            d.description = QString::fromUtf8(k->description);
            const QString opts = QString::fromUtf8(k->options);
            if (opts == QLatin1String("0=Disable|1=Enable")) {
                d.type = SettingDef::Type::Bool;
            } else if (!opts.isEmpty()) {
                // "0=Off|1=On|2=..." -> radio buttons when the values are 0..n-1
                const QStringList parts = opts.split(QLatin1Char('|'));
                bool sequential = true;
                for (int i = 0; i < parts.size(); ++i) {
                    if (parts.at(i).section(QLatin1Char('='), 0, 0).toInt() != i)
                        sequential = false;
                    d.labels << parts.at(i).section(QLatin1Char('='), 1);
                }
                d.type = sequential ? SettingDef::Type::Radio : SettingDef::Type::Integer;
                if (!sequential)
                    d.labels.clear();
            }
        } else {
            d.name = QStringLiteral("$%1").arg(id);
        }
        // Classic Grbl 1.1 types the template table doesn't spell out.
        switch (id) {
        case 2: case 3: case 23:
            d.type = SettingDef::Type::AxisMask;
            break;
        case 4: case 5: case 6: case 13: case 20: case 21: case 22: case 32:
            if (d.type != SettingDef::Type::Radio)
                d.type = SettingDef::Type::Bool;
            break;
        case 10:
            d.type = SettingDef::Type::Bitfield;
            d.labels = {QStringLiteral("Machine position (off: work position)"), QStringLiteral("Buffer state")};
            break;
        case 0: case 1: case 24: case 25: case 26: case 30: case 31:
            if (d.type == SettingDef::Type::Decimal)
                d.type = (id == 0 || id == 1 || id == 26) ? SettingDef::Type::Integer : SettingDef::Type::Decimal;
            break;
        default:
            break;
        }
        if (d.type == SettingDef::Type::AxisMask)
            d.labels = axisLabels(axisLetters);
        out.append(d);
    }
    return out;
}

bool sameValue(const QString &a, const QString &b)
{
    bool oka = false, okb = false;
    const double da = a.trimmed().toDouble(&oka);
    const double db = b.trimmed().toDouble(&okb);
    if (oka && okb)
        return std::abs(da - db) < 1e-9 * std::max({1.0, std::abs(da), std::abs(db)});
    return a.trimmed() == b.trimmed();
}

QString validate(const SettingDef &d, const QString &value)
{
    const QString v = value.trimmed();
    if (v.isEmpty())
        return d.allowNull || !d.isNumeric() ? QString() : QStringLiteral("A value is required");
    using T = SettingDef::Type;
    switch (d.type) {
    case T::String:
    case T::Password: {
        bool okMax = false;
        const int maxLen = d.max.toInt(&okMax);
        if (okMax && v.size() > maxLen)
            return QStringLiteral("At most %1 characters").arg(maxLen);
        return {};
    }
    case T::IPv4: {
        QHostAddress a;
        if (!a.setAddress(v) || a.protocol() != QAbstractSocket::IPv4Protocol)
            return QStringLiteral("Not an IPv4 address");
        return {};
    }
    default:
        break;
    }
    bool ok = false;
    const double n = v.toDouble(&ok);
    if (!ok)
        return QStringLiteral("Not a number");
    const bool integral = d.type != T::Decimal;
    if (integral && n != std::floor(n))
        return QStringLiteral("Must be a whole number");
    bool okMin = false, okMax = false;
    const double lo = d.min.toDouble(&okMin);
    const double hi = d.max.toDouble(&okMax);
    if (okMin && n < lo)
        return QStringLiteral("Minimum is %1").arg(d.min);
    if (okMax && n > hi)
        return QStringLiteral("Maximum is %1").arg(d.max);
    if (n < 0 && d.type != T::Decimal && d.type != T::Integer)
        return QStringLiteral("Must not be negative");
    return {};
}

} // namespace SettingsModel
