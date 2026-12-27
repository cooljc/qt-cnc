#pragma once

#include "gcodeparser.h"

#include <QMatrix4x4>
#include <QOpenGLBuffer>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLWidget>
#include <QPoint>
#include <QVector3D>

class QLabel;

// 3D toolpath preview: rapids, feed moves, completed portion, grid, axes and
// the current tool position. Left-drag orbits, right/middle-drag pans, the
// wheel zooms.
class ToolpathView : public QOpenGLWidget, protected QOpenGLFunctions
{
    Q_OBJECT
public:
    enum class Preset { Top, Front, Iso };

    explicit ToolpathView(QWidget *parent = nullptr);
    ~ToolpathView() override;

    // fit: frame the new toolpath (off when it is an edit of the one shown).
    void setToolpath(const Toolpath &tp, const QString &title, bool fit = true);
    void clearToolpath();
    void setToolPosition(const QVector3D &pos);
    // Job progress display. Segments before the tool's current position are
    // drawn as done; the search is bounded by the last acknowledged line.
    // Segments from source lines before fromSourceLine start out as done.
    void startTracking(int fromSourceLine = 0);
    void setAckedLine(int sourceLine);
    void finishTracking(bool completed);
    void setPlaceholderText(const QString &text);
    // Draws the moves from source lines first..last (0-based) highlighted,
    // e.g. the lines selected in the editor. -1 clears.
    void setHighlightedLines(int first, int last);

public slots:
    void viewPreset(ToolpathView::Preset p);
    void fitToView();

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;

private:
    void rebuildGrid();
    void advanceTracking();
    void updateOverlay();
    void layoutOverlay();
    void uploadToolpath();
    QMatrix4x4 viewMatrix() const;
    QMatrix4x4 projectionMatrix() const;
    QVector3D cameraPosition() const;
    void drawFlat(QOpenGLBuffer &buf, int vertexCount, GLenum mode, const QColor &c);
    float sceneRadius() const;

    QOpenGLShaderProgram m_program;
    QOpenGLBuffer m_pathVbo{QOpenGLBuffer::VertexBuffer};
    QOpenGLBuffer m_gridVbo{QOpenGLBuffer::VertexBuffer};
    QOpenGLBuffer m_axesVbo{QOpenGLBuffer::VertexBuffer};
    QOpenGLBuffer m_toolVbo{QOpenGLBuffer::VertexBuffer};
    bool m_glReady = false;
    bool m_pathDirty = false;
    bool m_gridDirty = true;

    Toolpath m_toolpath;
    QString m_title;
    QString m_placeholder;
    int m_pathVertexCount = 0;
    int m_gridVertexCount = 0;
    int m_gridMajorStart = 0;
    float m_gridStep = 10;

    QVector3D m_tool;
    QVector<int> m_segLine;   // source line of each segment
    int m_doneSegments = 0;
    int m_ackedLine = -1;
    int m_hlFirstSeg = 0;     // highlighted segments [first, end)
    int m_hlEndSeg = 0;
    bool m_tracking = false;

    // Camera (Z up)
    QVector3D m_target{0, 0, 0};
    float m_distance = 250;
    float m_yaw = -60;
    float m_pitch = 35;
    QPoint m_lastMouse;

    // Text overlay (plain widgets on top of the GL surface)
    QLabel *m_info = nullptr;
    QLabel *m_legend = nullptr;
    QLabel *m_gridLabel = nullptr;
    QLabel *m_placeholderLabel = nullptr;
};
