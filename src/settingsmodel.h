#pragma once

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

// Describes controller settings ($n=value) for the settings editor.
// grblHAL describes its own settings ($ES, $EG, $ESH); for classic Grbl the
// descriptions come from SettingsData (converted from OpenBuilds CONTROL).

struct SettingDef
{
    // grblHAL's external datatype numbering ($ES).
    enum class Type { Bool = 0, Bitfield, XBitfield, Radio, AxisMask, Integer, Decimal, String, Password, IPv4 };

    int id = -1;
    int group = 0;
    QString name;
    QString unit;
    Type type = Type::Decimal;
    QStringList labels; // bit names (Bitfield/XBitfield) or choices (Radio)
    QString format;     // raw format field, e.g. "#0.000"
    QString min;
    QString max;
    bool rebootRequired = false;
    bool allowNull = false;
    QString description;

    bool isNumeric() const { return type != Type::String && type != Type::Password && type != Type::IPv4; }
};

struct SettingGroup
{
    int id = 0;
    int parent = 0;
    QString name;
};

namespace SettingsModel {

// [SETTING:id|group|name|unit|datatype|format|min|max|reboot|allownull]
QVector<SettingDef> parseSettingDefs(const QStringList &lines);
// [SETTINGGROUP:id|parent|name]
QVector<SettingGroup> parseSettingGroups(const QStringList &lines);
// Adds descriptions from $ESH (tab separated: id, name, unit, datatype, format, description, ...).
void applySettingHelp(QVector<SettingDef> &defs, const QStringList &lines);

// Definitions for the settings a controller reported in $$ when it cannot
// describe them itself.
QVector<SettingDef> fallbackDefs(const QList<int> &ids, const QString &axisLetters);

// The checkbox labels for an axis mask.
QStringList axisLabels(const QString &axisLetters);

// Numeric comparison where possible, so "10.000" equals "10".
bool sameValue(const QString &a, const QString &b);

// Validates a value for a setting; returns an error message or an empty string.
QString validate(const SettingDef &def, const QString &value);

} // namespace SettingsModel
