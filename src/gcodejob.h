#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

// A G-code program prepared for streaming: comments and blank lines removed,
// each remaining block mapped back to its line in the source file.
struct GCodeJob
{
    struct Line
    {
        QByteArray text;    // what is sent (without the trailing '\n')
        int sourceLine = 0; // 0-based line index in the original file
    };

    QString fileName;
    QVector<Line> lines;
    int sourceLineCount = 0;
    bool announce = true; // controller logs "Job started/completed" (off for sections and macros)

    bool isEmpty() const { return lines.isEmpty(); }
};

// Strips ';' and '(...)' comments and '%' markers and trims whitespace.
// Returns an empty string if nothing is left to send.
QString stripGCodeComments(const QString &line);

GCodeJob prepareJob(const QStringList &sourceLines, const QString &fileName = QString());

// Returns the 0-based indices of job lines that are still too long to fit in the
// controller's receive buffer even with spaces removed (they would stall
// streaming). Lines that fit once spaces are removed are compacted in place.
QVector<int> fitJobToBuffer(GCodeJob &job, int rxBufferSize);

// A number for G-code: fixed point, trailing zeros trimmed ("10", "-2.5", "0.0254").
QString gcodeNumber(double v, int decimals = 4);
