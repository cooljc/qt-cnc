#include "statusreport.h"

#include <QStringList>

namespace {

int parseAxes(const QString &value, Axes &out)
{
    const QStringList parts = value.split(QLatin1Char(','));
    int n = 0;
    for (const QString &p : parts) {
        if (n >= kMaxAxes)
            break;
        bool ok = false;
        const double v = p.toDouble(&ok);
        if (!ok)
            break;
        out[n++] = v;
    }
    return n;
}

} // namespace

std::optional<StatusReport> parseStatusReport(const QString &raw)
{
    QString line = raw.trimmed();
    if (!line.startsWith(QLatin1Char('<')) || !line.endsWith(QLatin1Char('>')))
        return std::nullopt;
    line = line.mid(1, line.size() - 2);

    const QStringList fields = line.split(QLatin1Char('|'));
    if (fields.isEmpty() || fields.first().isEmpty())
        return std::nullopt;

    StatusReport r;
    {
        const QString &st = fields.first();
        const int colon = st.indexOf(QLatin1Char(':'));
        if (colon >= 0) {
            r.state = st.left(colon);
            bool ok = false;
            const int sub = st.mid(colon + 1).toInt(&ok);
            if (ok)
                r.subState = sub;
        } else {
            r.state = st;
        }
    }

    for (int i = 1; i < fields.size(); ++i) {
        const QString &f = fields.at(i);
        const int colon = f.indexOf(QLatin1Char(':'));
        if (colon < 0)
            continue;
        const QString key = f.left(colon);
        const QString value = f.mid(colon + 1);

        if (key == QLatin1String("MPos")) {
            r.axisCount = parseAxes(value, r.mpos);
            r.hasMPos = r.axisCount > 0;
        } else if (key == QLatin1String("WPos")) {
            r.axisCount = parseAxes(value, r.wpos);
            r.hasWPos = r.axisCount > 0;
        } else if (key == QLatin1String("WCO")) {
            r.hasWco = parseAxes(value, r.wco) > 0;
        } else if (key == QLatin1String("Ov")) {
            const QStringList p = value.split(QLatin1Char(','));
            if (p.size() >= 3) {
                r.hasOverrides = true;
                r.feedOverride = p.at(0).toInt();
                r.rapidOverride = p.at(1).toInt();
                r.spindleOverride = p.at(2).toInt();
            }
        } else if (key == QLatin1String("FS")) {
            const QStringList p = value.split(QLatin1Char(','));
            if (!p.isEmpty()) {
                r.hasFeed = true;
                r.feed = p.at(0).toDouble();
            }
            if (p.size() >= 2) {
                r.hasSpindle = true;
                r.spindle = p.at(1).toDouble();
            }
        } else if (key == QLatin1String("F")) {
            r.hasFeed = true;
            r.feed = value.toDouble();
        } else if (key == QLatin1String("Bf")) {
            const QStringList p = value.split(QLatin1Char(','));
            if (p.size() >= 2) {
                r.hasBuffer = true;
                r.plannerFree = p.at(0).toInt();
                r.rxFree = p.at(1).toInt();
            }
        } else if (key == QLatin1String("Ln")) {
            r.lineNumber = value.toInt();
        } else if (key == QLatin1String("Pn")) {
            r.pins = value;
        } else if (key == QLatin1String("A")) {
            r.hasAccessories = true;
            r.accessories = value;
        }
    }

    // Grbl only sends A: alongside Ov:. If Ov: is present but A: is not, all
    // accessories are off.
    if (r.hasOverrides)
        r.hasAccessories = true;

    return r;
}
