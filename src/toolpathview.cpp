#include "toolpathview.h"

#include <QLabel>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace {

constexpr float kFovDeg = 35.0f;

const char *kVertexShader = R"(
attribute highp vec3 a_pos;
attribute highp vec2 a_info;   // x: motion type (0 rapid, 1 feed), y: segment index
uniform highp mat4 u_mvp;
uniform highp float u_doneSeg;
uniform lowp float u_flat;
uniform lowp vec4 u_color;
varying lowp vec4 v_color;
void main() {
    gl_Position = u_mvp * vec4(a_pos, 1.0);
    if (u_flat > 0.5) {
        v_color = u_color;
    } else {
        bool done = a_info.y < u_doneSeg;
        if (a_info.x < 0.5)
            v_color = done ? vec4(0.35, 0.55, 0.40, 0.35) : vec4(0.98, 0.75, 0.15, 0.55);
        else
            v_color = done ? vec4(0.25, 0.85, 0.40, 1.0) : vec4(0.38, 0.65, 0.98, 1.0);
    }
}
)";

const char *kFragmentShader = R"(
varying lowp vec4 v_color;
void main() {
    gl_FragColor = v_color;
}
)";

float niceStep(float span)
{
    // Grid spacing of 1, 2 or 5 x 10^n giving roughly 10-25 lines.
    const float raw = std::max(span / 15.0f, 0.1f);
    const float mag = std::pow(10.0f, std::floor(std::log10(raw)));
    for (float m : {1.0f, 2.0f, 5.0f, 10.0f}) {
        if (raw <= m * mag)
            return m * mag;
    }
    return 10 * mag;
}

float niceStepFor(const Toolpath &tp)
{
    if (tp.empty)
        return niceStep(100);
    const float spanX = std::max(0.0f, tp.max.x()) - std::min(0.0f, tp.min.x());
    const float spanY = std::max(0.0f, tp.max.y()) - std::min(0.0f, tp.min.y());
    return niceStep(std::max(spanX, spanY));
}

} // namespace

ToolpathView::ToolpathView(QWidget *parent)
    : QOpenGLWidget(parent)
{
    setMinimumSize(300, 200);
    setFocusPolicy(Qt::ClickFocus);
    m_placeholder = tr("Open a G-code file (Ctrl+O) or drop one here");

    auto makeLabel = [this](const QString &css) {
        auto *l = new QLabel(this);
        l->setAttribute(Qt::WA_TransparentForMouseEvents);
        l->setTextFormat(Qt::RichText);
        l->setStyleSheet(css);
        return l;
    };
    m_info = makeLabel(QStringLiteral("color:#e2e8f0; background:transparent;"));
    m_gridLabel = makeLabel(QStringLiteral("color:#94a3b8; background:transparent;"));
    m_placeholderLabel = makeLabel(QStringLiteral("color:#94a3b8; background:transparent; font-size:14pt;"));
    m_placeholderLabel->setAlignment(Qt::AlignCenter);
    m_legend = makeLabel(QStringLiteral("color:#cbd5e1; background:transparent;"));
    auto swatch = [](const char *c, const QString &t) {
        return QStringLiteral("<span style=\"color:%1\">&#9644;</span>&nbsp;%2&nbsp;&nbsp;&nbsp;").arg(QLatin1String(c), t);
    };
    m_legend->setText(swatch("#61a6fa", tr("Cut")) + swatch("#fabf26", tr("Rapid")) + swatch("#40d966", tr("Done"))
                      + swatch("#f472b6", tr("Tool")));
    updateOverlay();
}

ToolpathView::~ToolpathView()
{
    if (!m_glReady)
        return;
    makeCurrent();
    m_pathVbo.destroy();
    m_gridVbo.destroy();
    m_axesVbo.destroy();
    m_toolVbo.destroy();
    doneCurrent();
}

void ToolpathView::setToolpath(const Toolpath &tp, const QString &title, bool fit)
{
    m_toolpath = tp;
    m_title = title;
    // Keep the source line of each segment on the CPU and give the GPU the
    // segment index instead, so progress can be shown part-way through a line.
    const int segs = m_toolpath.segmentCount();
    m_segLine.resize(segs);
    float *v = m_toolpath.vertices.data();
    for (int i = 0; i < segs; ++i) {
        m_segLine[i] = int(v[i * 10 + 4]);
        v[i * 10 + 4] = float(i);
        v[i * 10 + 9] = float(i);
    }
    m_doneSegments = 0;
    m_hlFirstSeg = m_hlEndSeg = 0;
    m_tracking = false;
    m_pathDirty = true;
    m_gridDirty = true;
    m_gridStep = niceStepFor(tp);
    updateOverlay();
    if (fit)
        fitToView();
    else
        update();
}

void ToolpathView::setHighlightedLines(int first, int last)
{
    int a = 0, b = 0;
    if (first >= 0 && last >= first) {
        // Segments are in source-line order.
        a = int(std::lower_bound(m_segLine.cbegin(), m_segLine.cend(), first) - m_segLine.cbegin());
        b = int(std::upper_bound(m_segLine.cbegin(), m_segLine.cend(), last) - m_segLine.cbegin());
    }
    if (a == m_hlFirstSeg && b == m_hlEndSeg)
        return;
    m_hlFirstSeg = a;
    m_hlEndSeg = b;
    update();
}

void ToolpathView::clearToolpath()
{
    setToolpath(Toolpath{}, QString());
}

void ToolpathView::setToolPosition(const QVector3D &pos)
{
    if (pos == m_tool)
        return;
    m_tool = pos;
    if (m_tracking)
        advanceTracking();
    update();
}

void ToolpathView::startTracking(int fromSourceLine)
{
    m_tracking = true;
    m_doneSegments = 0;
    while (m_doneSegments < m_segLine.size() && m_segLine.at(m_doneSegments) < fromSourceLine)
        ++m_doneSegments;
    m_ackedLine = -1;
    update();
}

void ToolpathView::setAckedLine(int sourceLine)
{
    m_ackedLine = sourceLine;
    if (m_tracking)
        advanceTracking();
}

void ToolpathView::finishTracking(bool completed)
{
    m_tracking = false;
    if (completed)
        m_doneSegments = m_toolpath.segmentCount();
    update();
}

void ToolpathView::advanceTracking()
{
    // The controller acknowledges lines when they are planned, well before
    // they are executed. Find where the tool really is: search forward from
    // the last known segment, among segments from acknowledged lines, for
    // the first one the tool lies on.
    const int segs = m_toolpath.segmentCount();
    const float *v = m_toolpath.vertices.constData();
    constexpr float tol = 0.05f; // mm; status is reported to 0.001, arcs are chorded to 0.01
    for (int i = m_doneSegments; i < segs && m_segLine[i] <= m_ackedLine; ++i) {
        const QVector3D a(v[i * 10], v[i * 10 + 1], v[i * 10 + 2]);
        const QVector3D b(v[i * 10 + 5], v[i * 10 + 6], v[i * 10 + 7]);
        const QVector3D ab = b - a;
        const float len2 = QVector3D::dotProduct(ab, ab);
        float t = len2 > 0 ? QVector3D::dotProduct(m_tool - a, ab) / len2 : 0.0f;
        t = std::clamp(t, 0.0f, 1.0f);
        if ((a + ab * t - m_tool).length() <= tol) {
            // At the very end of a segment, that segment is done.
            m_doneSegments = (t >= 1.0f - 1e-4f) ? i + 1 : i;
            return;
        }
    }
}

void ToolpathView::setPlaceholderText(const QString &text)
{
    m_placeholder = text;
    updateOverlay();
}

float ToolpathView::sceneRadius() const
{
    if (m_toolpath.empty)
        return 60.0f;
    return std::max(5.0f, (m_toolpath.max - m_toolpath.min).length() * 0.5f);
}

void ToolpathView::fitToView()
{
    if (m_toolpath.empty)
        m_target = QVector3D(0, 0, 0);
    else
        m_target = (m_toolpath.min + m_toolpath.max) * 0.5f;
    const float aspect = height() > 0 ? float(width()) / float(height()) : 1.0f;
    const float halfFov = qDegreesToRadians(kFovDeg) * 0.5f * std::min(1.0f, aspect);
    m_distance = sceneRadius() / std::sin(halfFov) * 1.1f;
    update();
}

void ToolpathView::viewPreset(Preset p)
{
    switch (p) {
    case Preset::Top: m_yaw = -90; m_pitch = 89.9f; break;
    case Preset::Front: m_yaw = -90; m_pitch = 0; break;
    case Preset::Iso: m_yaw = -60; m_pitch = 35; break;
    }
    fitToView();
}

QVector3D ToolpathView::cameraPosition() const
{
    const float y = qDegreesToRadians(m_yaw);
    const float p = qDegreesToRadians(m_pitch);
    return m_target + m_distance * QVector3D(std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), std::sin(p));
}

QMatrix4x4 ToolpathView::viewMatrix() const
{
    QMatrix4x4 v;
    v.lookAt(cameraPosition(), m_target, QVector3D(0, 0, 1));
    return v;
}

QMatrix4x4 ToolpathView::projectionMatrix() const
{
    QMatrix4x4 p;
    const float aspect = height() > 0 ? float(width()) / float(height()) : 1.0f;
    p.perspective(kFovDeg, aspect, std::max(0.01f, m_distance * 0.01f), m_distance * 50.0f + sceneRadius() * 4);
    return p;
}

void ToolpathView::initializeGL()
{
    initializeOpenGLFunctions();
    m_program.addShaderFromSourceCode(QOpenGLShader::Vertex, kVertexShader);
    m_program.addShaderFromSourceCode(QOpenGLShader::Fragment, kFragmentShader);
    m_program.bindAttributeLocation("a_pos", 0);
    m_program.bindAttributeLocation("a_info", 1);
    if (!m_program.link())
        qWarning("Toolpath shader link failed: %s", qPrintable(m_program.log()));

    for (QOpenGLBuffer *b : {&m_pathVbo, &m_gridVbo, &m_axesVbo, &m_toolVbo}) {
        b->create();
        b->setUsagePattern(QOpenGLBuffer::StaticDraw);
    }
    m_toolVbo.setUsagePattern(QOpenGLBuffer::DynamicDraw);
    m_glReady = true;
    m_pathDirty = true;
    m_gridDirty = true;
}

void ToolpathView::resizeGL(int, int)
{
}

void ToolpathView::uploadToolpath()
{
    m_pathVbo.bind();
    m_pathVbo.allocate(m_toolpath.vertices.constData(), int(m_toolpath.vertices.size() * sizeof(float)));
    m_pathVbo.release();
    m_pathVertexCount = int(m_toolpath.vertices.size() / 5);
    m_pathDirty = false;
}

void ToolpathView::rebuildGrid()
{
    // Grid on Z=0 covering the toolpath and the origin, plus XYZ axes.
    QVector3D lo(-50, -50, 0), hi(50, 50, 0);
    if (!m_toolpath.empty) {
        lo = QVector3D(std::min(0.0f, m_toolpath.min.x()), std::min(0.0f, m_toolpath.min.y()), 0);
        hi = QVector3D(std::max(0.0f, m_toolpath.max.x()), std::max(0.0f, m_toolpath.max.y()), 0);
    }
    const float step = niceStepFor(m_toolpath);
    m_gridStep = step;
    const float x0 = std::floor(lo.x() / step - 1) * step, x1 = std::ceil(hi.x() / step + 1) * step;
    const float y0 = std::floor(lo.y() / step - 1) * step, y1 = std::ceil(hi.y() / step + 1) * step;

    QVector<float> minor;
    QVector<float> major;
    auto add = [](QVector<float> &v, float ax, float ay, float bx, float by) {
        v << ax << ay << 0.f << bx << by << 0.f;
    };
    for (float x = x0; x <= x1 + step * 0.01f; x += step) {
        const bool isMajor = std::fmod(std::fabs(std::round(x / step)), 5.0f) < 0.5f;
        add(isMajor ? major : minor, x, y0, x, y1);
    }
    for (float y = y0; y <= y1 + step * 0.01f; y += step) {
        const bool isMajor = std::fmod(std::fabs(std::round(y / step)), 5.0f) < 0.5f;
        add(isMajor ? major : minor, x0, y, x1, y);
    }
    m_gridMajorStart = int(minor.size() / 3);
    minor += major;
    m_gridVertexCount = int(minor.size() / 3);
    m_gridVbo.bind();
    m_gridVbo.allocate(minor.constData(), int(minor.size() * sizeof(float)));
    m_gridVbo.release();

    const float a = step * 2;
    const float axes[] = {0, 0, 0, a, 0, 0, 0, 0, 0, 0, a, 0, 0, 0, 0, 0, 0, a};
    m_axesVbo.bind();
    m_axesVbo.allocate(axes, sizeof(axes));
    m_axesVbo.release();
    m_gridDirty = false;
}

void ToolpathView::drawFlat(QOpenGLBuffer &buf, int vertexCount, GLenum mode, const QColor &c)
{
    if (vertexCount <= 0)
        return;
    buf.bind();
    m_program.setUniformValue("u_flat", 1.0f);
    m_program.setUniformValue("u_color", c);
    m_program.enableAttributeArray(0);
    m_program.setAttributeBuffer(0, GL_FLOAT, 0, 3, 3 * sizeof(float));
    m_program.disableAttributeArray(1);
    glDrawArrays(mode, 0, vertexCount);
    buf.release();
}

void ToolpathView::paintGL()
{
    glClearColor(0.11f, 0.13f, 0.17f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (!m_program.isLinked())
        return;

    if (m_pathDirty)
        uploadToolpath();
    if (m_gridDirty)
        rebuildGrid();

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    const QMatrix4x4 mvp = projectionMatrix() * viewMatrix();
    m_program.bind();
    m_program.setUniformValue("u_mvp", mvp);
    m_program.setUniformValue("u_doneSeg", float(m_doneSegments));

    // Grid (minor, then major lines)
    if (m_gridVertexCount > 0) {
        m_gridVbo.bind();
        m_program.setUniformValue("u_flat", 1.0f);
        m_program.enableAttributeArray(0);
        m_program.setAttributeBuffer(0, GL_FLOAT, 0, 3, 3 * sizeof(float));
        m_program.disableAttributeArray(1);
        m_program.setUniformValue("u_color", QColor(70, 80, 98, 140));
        glDrawArrays(GL_LINES, 0, m_gridMajorStart);
        m_program.setUniformValue("u_color", QColor(95, 108, 130, 220));
        glDrawArrays(GL_LINES, m_gridMajorStart, m_gridVertexCount - m_gridMajorStart);
        m_gridVbo.release();
    }

    // Axes
    glLineWidth(2.0f);
    m_axesVbo.bind();
    m_program.enableAttributeArray(0);
    m_program.setAttributeBuffer(0, GL_FLOAT, 0, 3, 3 * sizeof(float));
    m_program.disableAttributeArray(1);
    const QColor axisColors[3] = {QColor(239, 68, 68), QColor(34, 197, 94), QColor(59, 130, 246)};
    for (int i = 0; i < 3; ++i) {
        m_program.setUniformValue("u_color", axisColors[i]);
        glDrawArrays(GL_LINES, i * 2, 2);
    }
    m_axesVbo.release();
    glLineWidth(1.0f);

    // Toolpath
    if (m_pathVertexCount > 0) {
        glLineWidth(1.5f);
        m_pathVbo.bind();
        m_program.setUniformValue("u_flat", 0.0f);
        m_program.enableAttributeArray(0);
        m_program.enableAttributeArray(1);
        m_program.setAttributeBuffer(0, GL_FLOAT, 0, 3, 5 * sizeof(float));
        m_program.setAttributeBuffer(1, GL_FLOAT, 3 * sizeof(float), 2, 5 * sizeof(float));
        glDrawArrays(GL_LINES, 0, m_pathVertexCount);
        m_program.disableAttributeArray(1);
        if (m_hlEndSeg > m_hlFirstSeg && m_hlEndSeg * 2 <= m_pathVertexCount) {
            // Highlighted lines on top of everything, so they show through.
            glDepthFunc(GL_ALWAYS);
            glLineWidth(3.0f);
            m_program.setUniformValue("u_flat", 1.0f);
            m_program.setUniformValue("u_color", QColor(255, 255, 255));
            glDrawArrays(GL_LINES, m_hlFirstSeg * 2, (m_hlEndSeg - m_hlFirstSeg) * 2);
            glDepthFunc(GL_LEQUAL);
        }
        m_pathVbo.release();
        glLineWidth(1.0f);
    }

    // The segment being cut: draw the part already done.
    if (m_tracking && m_doneSegments < m_toolpath.segmentCount()) {
        const float *sv = m_toolpath.vertices.constData() + m_doneSegments * 10;
        if (sv[3] > 0.5f) { // feed move
            const float part[6] = {sv[0], sv[1], sv[2], m_tool.x(), m_tool.y(), m_tool.z()};
            m_toolVbo.bind();
            m_toolVbo.allocate(part, sizeof(part));
            m_toolVbo.release();
            glLineWidth(1.5f);
            drawFlat(m_toolVbo, 2, GL_LINES, QColor(64, 217, 102));
            glLineWidth(1.0f);
        }
    }

    // Tool marker: a cone pointing down at the tool tip, drawn on top.
    {
        const float s = std::max(m_gridStep * 0.6f, sceneRadius() * 0.04f);
        const QVector3D t = m_tool;
        QVector<float> v;
        const int n = 16;
        for (int i = 0; i < n; ++i) {
            const float a0 = 2 * float(M_PI) * i / n, a1 = 2 * float(M_PI) * (i + 1) / n;
            const QVector3D p0 = t + QVector3D(std::cos(a0) * s * 0.35f, std::sin(a0) * s * 0.35f, s);
            const QVector3D p1 = t + QVector3D(std::cos(a1) * s * 0.35f, std::sin(a1) * s * 0.35f, s);
            v << p0.x() << p0.y() << p0.z() << p1.x() << p1.y() << p1.z();
            if (i % 4 == 0)
                v << p0.x() << p0.y() << p0.z() << t.x() << t.y() << t.z();
        }
        v << t.x() << t.y() << t.z() + s << t.x() << t.y() << t.z() + s * 2.5f;
        m_toolVbo.bind();
        m_toolVbo.allocate(v.constData(), int(v.size() * sizeof(float)));
        m_toolVbo.release();
        glDisable(GL_DEPTH_TEST);
        glLineWidth(2.0f);
        drawFlat(m_toolVbo, int(v.size() / 3), GL_LINES, QColor(244, 114, 182));
        glLineWidth(1.0f);
    }

    // Leave a clean GL state for Qt's own compositing.
    m_program.disableAttributeArray(0);
    m_program.disableAttributeArray(1);
    m_program.release();
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glLineWidth(1.0f);

}

void ToolpathView::resizeEvent(QResizeEvent *e)
{
    QOpenGLWidget::resizeEvent(e);
    layoutOverlay();
}

void ToolpathView::layoutOverlay()
{
    m_info->adjustSize();
    m_info->move(10, 8);
    m_legend->adjustSize();
    m_legend->move(10, height() - m_legend->height() - 6);
    m_gridLabel->adjustSize();
    m_gridLabel->move(width() - m_gridLabel->width() - 10, height() - m_gridLabel->height() - 6);
    m_placeholderLabel->setGeometry(rect());
}

void ToolpathView::updateOverlay()
{
    QString info;
    if (!m_title.isEmpty())
        info += QStringLiteral("<b>%1</b><br>").arg(m_title.toHtmlEscaped());
    if (!m_toolpath.empty) {
        const QVector3D size = m_toolpath.max - m_toolpath.min;
        info += tr("Size: %1 x %2 x %3 mm").arg(size.x(), 0, 'f', 2).arg(size.y(), 0, 'f', 2).arg(size.z(), 0, 'f', 2);
        info += QStringLiteral("<br>");
        info += tr("X %1 .. %2 &nbsp; Y %3 .. %4 &nbsp; Z %5 .. %6")
                    .arg(m_toolpath.min.x(), 0, 'f', 2).arg(m_toolpath.max.x(), 0, 'f', 2)
                    .arg(m_toolpath.min.y(), 0, 'f', 2).arg(m_toolpath.max.y(), 0, 'f', 2)
                    .arg(m_toolpath.min.z(), 0, 'f', 2).arg(m_toolpath.max.z(), 0, 'f', 2);
    }
    m_info->setText(info);
    m_info->setVisible(!info.isEmpty());
    m_placeholderLabel->setText(m_placeholder);
    m_placeholderLabel->setVisible(m_toolpath.empty && m_title.isEmpty() && !m_placeholder.isEmpty());
    m_gridLabel->setText(tr("Grid %1 mm").arg(m_gridStep));
    layoutOverlay();
}

void ToolpathView::mousePressEvent(QMouseEvent *e)
{
    m_lastMouse = e->position().toPoint();
}

void ToolpathView::mouseMoveEvent(QMouseEvent *e)
{
    const QPoint p = e->position().toPoint();
    const QPoint d = p - m_lastMouse;
    m_lastMouse = p;
    if (e->buttons() & Qt::LeftButton) {
        m_yaw -= d.x() * 0.4f;
        m_pitch = std::clamp(m_pitch + d.y() * 0.4f, -89.9f, 89.9f);
        update();
    } else if (e->buttons() & (Qt::RightButton | Qt::MiddleButton)) {
        const QVector3D forward = (m_target - cameraPosition()).normalized();
        const QVector3D right = QVector3D::crossProduct(forward, QVector3D(0, 0, 1)).normalized();
        const QVector3D up = QVector3D::crossProduct(right, forward).normalized();
        const float scale = 2.0f * m_distance * std::tan(qDegreesToRadians(kFovDeg) * 0.5f) / std::max(1, height());
        m_target += (-right * d.x() + up * d.y()) * scale;
        update();
    }
}

void ToolpathView::wheelEvent(QWheelEvent *e)
{
    const float steps = e->angleDelta().y() / 120.0f;
    m_distance = std::clamp(m_distance * std::pow(0.85f, steps), 0.5f, 100000.0f);
    update();
}

void ToolpathView::mouseDoubleClickEvent(QMouseEvent *)
{
    fitToView();
}
