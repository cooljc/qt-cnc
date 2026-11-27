#pragma once

#include <QStringList>
#include <QVector3D>
#include <QVector>

// Toolpath geometry extracted from a G-code program for display.
//
// Positions are in millimetres in the work coordinate system. Each segment is
// stored as two vertices of 5 floats: x, y, z, motion type, source line index.
// That layout is uploaded to the GPU as-is.
struct Toolpath
{
    enum MotionType { Rapid = 0, Feed = 1 };

    QVector<float> vertices;    // 2 vertices * 5 floats per segment
    QVector3D min;
    QVector3D max;
    bool empty = true;          // no motion at all
    int sourceLineCount = 0;
    double rapidLength = 0;     // mm
    double feedLength = 0;      // mm
    QStringList warnings;       // unsupported commands etc. (deduplicated)

    int segmentCount() const { return int(vertices.size() / 10); }
};

Toolpath parseToolpath(const QStringList &lines);
