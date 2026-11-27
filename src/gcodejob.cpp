#include "gcodejob.h"

QString stripGCodeComments(const QString &line)
{
    QString out;
    out.reserve(line.size());
    bool inParen = false;
    for (const QChar c : line) {
        if (inParen) {
            if (c == QLatin1Char(')'))
                inParen = false;
            continue;
        }
        if (c == QLatin1Char('('))
            inParen = true;
        else if (c == QLatin1Char(';'))
            break;
        else if (c == QLatin1Char('%'))
            continue;
        else
            out.append(c);
    }
    return out.trimmed();
}

GCodeJob prepareJob(const QStringList &sourceLines, const QString &fileName)
{
    GCodeJob job;
    job.fileName = fileName;
    job.sourceLineCount = int(sourceLines.size());
    job.lines.reserve(sourceLines.size());
    for (int i = 0; i < sourceLines.size(); ++i) {
        const QString s = stripGCodeComments(sourceLines.at(i));
        if (!s.isEmpty())
            job.lines.append({s.toLatin1(), i});
    }
    return job;
}

QVector<int> fitJobToBuffer(GCodeJob &job, int rxBufferSize)
{
    // A block plus its '\n' must fit in the controller's receive buffer, with
    // one byte of headroom, or the streamer can never send it.
    const int maxLen = rxBufferSize - 2;
    QVector<int> tooLong;
    for (int i = 0; i < job.lines.size(); ++i) {
        QByteArray &t = job.lines[i].text;
        if (t.size() <= maxLen)
            continue;
        t.replace(' ', QByteArray());
        t.replace('\t', QByteArray());
        if (t.size() > maxLen)
            tooLong.append(i);
    }
    return tooLong;
}

QString gcodeNumber(double v, int decimals)
{
    QString s = QString::number(v, 'f', decimals);
    if (s.contains(QLatin1Char('.'))) {
        while (s.endsWith(QLatin1Char('0')))
            s.chop(1);
        if (s.endsWith(QLatin1Char('.')))
            s.chop(1);
    }
    if (s == QLatin1String("-0"))
        s = QStringLiteral("0");
    return s;
}
