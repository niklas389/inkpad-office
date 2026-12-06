#include "pagecanvas.h"

#include <QPainter>
#include <QTouchEvent>
#include <QtDebug>
#include <cmath>

#include "inkbridge.h"
#include "inkcore/editor.h"
#include "inkcore/render.h"
#include "notesbackend.h"

using namespace inkcore;

PageCanvas::PageCanvas(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAcceptTouchEvents(true);
    setAcceptedMouseButtons(Qt::LeftButton);
    setAntialiasing(false);
    setOpaquePainting(true);
    setFillColor(Qt::white);
    m_settle.setSingleShot(true);
    m_settle.setInterval(qEnvironmentVariableIntValue("INKNOTES_SETTLE_MS") > 0
                             ? qEnvironmentVariableIntValue("INKNOTES_SETTLE_MS") : 900);
    connect(&m_settle, &QTimer::timeout, this, &PageCanvas::settle);
}

void PageCanvas::settle() {
    QElapsedTimer t;
    t.start();
    if (!m_pendingRect.empty()) {
        const RectF &r = m_pendingRect;
        update(QRect((int)(m_ox + r.x0 * m_scale) - 4, (int)(m_oy + r.y0 * m_scale) - 4,
                     (int)((r.x1 - r.x0) * m_scale) + 8, (int)((r.y1 - r.y0) * m_scale) + 8));
    }
    m_pendingRect = RectF{};
    if (m_pendingSave && m_backend) m_backend->edited(false);
    m_pendingSave = false;
    qInfo() << "settled (repaint queued, saved) in" << t.elapsed() << "ms";
}

void PageCanvas::setBackend(NotesBackend *b) {
    if (m_backend == b) return;
    if (m_backend) disconnect(m_backend, nullptr, this, nullptr);
    m_backend = b;
    if (b) {
        connect(b, &NotesBackend::pageChanged, this, &PageCanvas::rerenderAll);
        connect(b, &NotesBackend::documentChanged, this, &PageCanvas::rerenderAll);
        connect(b, &NotesBackend::contentChanged, this, &PageCanvas::rerenderAll);
        connect(b, &NotesBackend::selectionChanged, this, [this] { update(); });
    }
    emit backendChanged();
    rerenderAll();
}

void PageCanvas::geometryChange(const QRectF &n, const QRectF &o) {
    QQuickPaintedItem::geometryChange(n, o);
    updateGeometry();
    update();
}

void PageCanvas::updateGeometry() {
    Page *p = m_backend ? m_backend->page() : nullptr;
    float pw = p ? p->width : 1404, ph = p ? p->height : 1872;
    if (width() <= 0 || height() <= 0) return;
    m_scale = std::min((float)width() / pw, (float)height() / ph);
    m_ox = ((float)width() - pw * m_scale) / 2;
    m_oy = 0;
}

QPointF PageCanvas::toPage(QPointF item) const {
    return {(item.x() - m_ox) / m_scale, (item.y() - m_oy) / m_scale};
}

QPointF PageCanvas::toScreen(float px, float py) const {
    return mapToScene(QPointF(m_ox + px * m_scale, m_oy + py * m_scale));
}

static QImage toQImage(const GrayImage &g) {
    QImage img(g.width, g.height, QImage::Format_Grayscale8);
    for (int y = 0; y < g.height; y++) memcpy(img.scanLine(y), &g.px[(size_t)y * g.width], (size_t)g.width);
    return img;
}

void PageCanvas::rerenderAll() {
    m_settle.stop();
    m_pendingRect = RectF{};
    updateGeometry();
    Page *p = m_backend ? m_backend->page() : nullptr;
    if (!p) {
        m_img = QImage();
        update();
        return;
    }
    QElapsedTimer t;
    t.start();
    GrayImage g((int)p->width, (int)p->height);
    render_page(*p, g, RectF{0, 0, p->width, p->height}, 1.0f);
    m_img = toQImage(g);
    qInfo() << "page rendered in" << t.elapsed() << "ms";
    update();
}

void PageCanvas::rerenderRegion(const RectF &r, bool repaint) {
    Page *p = m_backend ? m_backend->page() : nullptr;
    if (!p || m_img.isNull() || r.empty()) return;
    int x0 = std::max(0, (int)std::floor(r.x0) - 2), y0 = std::max(0, (int)std::floor(r.y0) - 2);
    int x1 = std::min((int)p->width, (int)std::ceil(r.x1) + 2), y1 = std::min((int)p->height, (int)std::ceil(r.y1) + 2);
    if (x1 <= x0 || y1 <= y0) return;
    GrayImage g(x1 - x0, y1 - y0);
    render_page(*p, g, RectF{(float)x0, (float)y0, (float)x1, (float)y1}, 1.0f);
    for (int y = 0; y < g.height; y++) memcpy(m_img.scanLine(y0 + y) + x0, &g.px[(size_t)y * g.width], (size_t)g.width);
    if (!repaint) return;
    update(QRect((int)(m_ox + x0 * m_scale) - 2, (int)(m_oy + y0 * m_scale) - 2,
                 (int)((x1 - x0) * m_scale) + 4, (int)((y1 - y0) * m_scale) + 4));
}

void PageCanvas::paint(QPainter *painter) {
    if (m_img.isNull()) return;
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
    QRectF target(m_ox, m_oy, m_img.width() * m_scale, m_img.height() * m_scale);
    painter->drawImage(target, m_img);
    if (m_cursorVisible) {
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(QPen(Qt::black, 2));
        painter->setBrush(Qt::NoBrush);
        float r = eraseRadius() * m_scale;
        painter->drawEllipse(QPointF(m_ox + m_cursor.x() * m_scale, m_oy + m_cursor.y() * m_scale), r, r);
    }
    if (m_backend && m_backend->hasSelection() && m_backend->editor()) {
        RectF b = m_backend->editor()->selection_bounds(m_backend->selection());
        QPen pen(Qt::black, 2, Qt::DashLine);
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(QRectF(m_ox + b.x0 * m_scale - 6, m_oy + b.y0 * m_scale - 6,
                                 (b.x1 - b.x0) * m_scale + 12, (b.y1 - b.y0) * m_scale + 12));
    }
}

void PageCanvas::liveSegment(float ax, float ay, float bx, float by, float widthPage) {
    if (!m_fastInk || !inkbridge::available()) return;
    QPointF a = toScreen(ax, ay), b = toScreen(bx, by);
    inkbridge::draw_segment((int)std::lround(a.x()), (int)std::lround(a.y()), (int)std::lround(b.x()),
                            (int)std::lround(b.y()), std::max(1, (int)std::lround(widthPage * m_scale)));
    inkbridge::flush();
}

void PageCanvas::begin(QPointF itemPos, float pressure) {
    if (!m_backend || !m_backend->editor()) return;
    m_settle.stop();  // keep deferring while the user keeps writing
    QPointF pp = toPage(itemPos);
    const QString mode = m_forceMode.isEmpty() ? m_backend->mode() : m_forceMode;
    m_path.clear();
    m_clock.start();
    if (mode == QLatin1String("draw")) {
        m_phase = Phase::Drawing;
        m_stroke = std::make_shared<Stroke>();
        m_stroke->tool = m_backend->toolEnum();
        m_stroke->width = m_backend->strokeWidth();
        m_stroke->created_ms = now_ms();
        Sample s;
        s.x = (float)pp.x();
        s.y = (float)pp.y();
        s.pressure = pressure;
        m_stroke->samples.push_back(s);
        if (m_stroke->tool != Tool::Highlighter) liveSegment(s.x, s.y, s.x, s.y, m_stroke->width);
    } else if (mode == QLatin1String("erase") || mode == QLatin1String("eraseArea")) {
        m_phase = Phase::Erasing;
        m_eraseKind = mode;
        m_path.push_back({(float)pp.x(), (float)pp.y()});
        m_eraseFrom = 0;
        m_eraseClock.start();
        m_backend->editor()->begin_group();  // the whole gesture is one undo step
        moveCursor(pp);
        eraseStep();
    } else if (mode == QLatin1String("lasso")) {
        if (m_backend->hasSelection()) {
            RectF b = m_backend->editor()->selection_bounds(m_backend->selection());
            if (pp.x() >= b.x0 - 20 && pp.x() <= b.x1 + 20 && pp.y() >= b.y0 - 20 && pp.y() <= b.y1 + 20) {
                m_phase = Phase::Moving;
                m_moveStart = m_moveLast = pp;
                return;
            }
            m_backend->clearSelection();
        }
        m_phase = Phase::Lasso;
        m_path.push_back({(float)pp.x(), (float)pp.y()});
    }
}

void PageCanvas::move(QPointF itemPos, float pressure) {
    QPointF pp = toPage(itemPos);
    switch (m_phase) {
    case Phase::Drawing: {
        Sample s;
        s.x = (float)pp.x();
        s.y = (float)pp.y();
        s.pressure = pressure;
        s.t_ms = (uint32_t)m_clock.elapsed();
        const Sample &last = m_stroke->samples.back();
        if (std::hypot(s.x - last.x, s.y - last.y) < 0.75f) return;
        if (m_stroke->tool != Tool::Highlighter) {
            float w = m_stroke->width;
            if (m_stroke->tool == Tool::Ballpoint || m_stroke->tool == Tool::Pencil) w *= 0.6f + 0.4f * pressure;
            liveSegment(last.x, last.y, s.x, s.y, w);
        }
        m_stroke->samples.push_back(s);
        break;
    }
    case Phase::Erasing: {
        m_path.push_back({(float)pp.x(), (float)pp.y()});
        moveCursor(pp);
        // erase while moving, like Samsung Notes; throttled because every
        // step repaints through Qt
        if (m_eraseClock.elapsed() >= m_eraseIntervalMs) eraseStep();
        break;
    }
    case Phase::Lasso: {
        const PointF &last = m_path.back();
        if (std::hypot(pp.x() - last.x, pp.y() - last.y) < 3) return;
        liveSegment(last.x, last.y, (float)pp.x(), (float)pp.y(), 1.5f / m_scale);
        m_path.push_back({(float)pp.x(), (float)pp.y()});
        break;
    }
    case Phase::Moving:
        m_moveLast = pp;
        break;
    case Phase::Idle:
        break;
    }
}

void PageCanvas::end() {
    if (!m_backend || !m_backend->editor()) {
        m_phase = Phase::Idle;
        return;
    }
    Editor *ed = m_backend->editor();
    size_t page = (size_t)m_backend->pageIndex(), layer = m_backend->layer();
    switch (m_phase) {
    case Phase::Drawing: {
        QElapsedTimer t;
        t.start();
        RectF r = m_stroke->bounds();
        size_t n = m_stroke->samples.size();
        ed->add_stroke(page, layer, m_stroke);
        m_stroke.reset();
        if (m_fastInk && inkbridge::available()) {
            // ink is already on screen: update the page image now (cheap, no
            // screen refresh) and leave the Qt repaint and saving for later
            rerenderRegion(r, false);
            m_pendingRect.add(r);
            m_pendingSave = true;
            qInfo() << "stroke committed:" << n << "samples, pen-up work" << t.elapsed() << "ms";
        } else {
            rerenderRegion(r);
            m_backend->edited(false);
        }
        break;
    }
    case Phase::Erasing: {
        eraseStep();
        ed->end_group();
        moveCursor(QPointF(), false);
        break;
    }
    case Phase::Lasso: {
        RectF r;
        for (const PointF &p : m_path) r.add(p.x, p.y, 4);
        Selection sel = ed->select_lasso(page, layer, m_path);
        rerenderRegion(r);  // remove lasso line
        m_backend->setSelection(sel);
        break;
    }
    case Phase::Moving: {
        float dx = (float)(m_moveLast.x() - m_moveStart.x()), dy = (float)(m_moveLast.y() - m_moveStart.y());
        if (std::fabs(dx) + std::fabs(dy) > 2) {
            ed->transform_selection(m_backend->selection(), Affine::translate(dx, dy));
            m_backend->edited();
        }
        break;
    }
    case Phase::Idle:
        break;
    }
    m_path.clear();
    m_phase = Phase::Idle;
    if (m_pendingSave || !m_pendingRect.empty()) m_settle.start();
}

// Fast path for erasing: copy the rendered page image straight into the
// screen buffer (scaled, nearest pixel) and refresh it with DynamicUpdateBW,
// optionally with the eraser circle on top. Returns false if not available.
bool PageCanvas::fastBlit(QRect sr, bool ring) {
    const inkbridge::Framebuffer *fb = m_fastInk ? inkbridge::framebuffer() : nullptr;
    if (!fb || m_img.isNull()) return false;
    const QPointF o = mapToScene(QPointF(0, 0));
    QRect itemScreen = QRectF(o, size()).toAlignedRect();
    sr = sr.intersected(QRect(0, 0, fb->width, fb->height)).intersected(itemScreen);
    if (sr.isEmpty()) return true;
    const float inv = 1.0f / m_scale;
    const float rc = eraseRadius() * m_scale;
    const QPointF cc = toScreen((float)m_cursor.x(), (float)m_cursor.y());
    for (int sy = sr.top(); sy <= sr.bottom(); sy++) {
        unsigned char *row = fb->addr + (size_t)sy * fb->stride;
        const int py = (int)((sy + 0.5f - o.y() - m_oy) * inv);
        const bool rowIn = py >= 0 && py < m_img.height();
        const uchar *src = rowIn ? m_img.constScanLine(py) : nullptr;
        for (int sx = sr.left(); sx <= sr.right(); sx++) {
            const int px = (int)((sx + 0.5f - o.x() - m_ox) * inv);
            unsigned char v = (rowIn && px >= 0 && px < m_img.width()) ? src[px] : 255;
            if (ring) {
                float d = std::hypot(sx + 0.5f - (float)cc.x(), sy + 0.5f - (float)cc.y());
                if (std::fabs(d - rc) < 1.2f) v = 0;
            }
            row[sx] = v;
        }
    }
    inkbridge::mark(sr.x(), sr.y(), sr.width(), sr.height());
    return true;
}

QRect PageCanvas::screenRectOf(const RectF &r) const {
    QPointF a = toScreen(r.x0, r.y0), b = toScreen(r.x1, r.y1);
    return QRectF(a, b).normalized().toAlignedRect().adjusted(-3, -3, 3, 3);
}

float PageCanvas::eraseRadius() const {
    return (m_eraseKind == QLatin1String("erase") ? 8.0f : 14.0f) * (1 + (m_backend ? m_backend->sizeIndex() : 1));
}

// Circle around the pen tip while erasing, painted by Qt in paint().
void PageCanvas::moveCursor(QPointF pagePos, bool visible) {
    auto ringRect = [this](QPointF c) {
        float r = eraseRadius();
        return RectF{(float)c.x() - r, (float)c.y() - r, (float)c.x() + r, (float)c.y() + r};
    };
    RectF area;
    if (m_cursorVisible) area.add(ringRect(m_cursor));
    m_cursorVisible = visible;
    m_cursor = pagePos;
    if (visible) area.add(ringRect(m_cursor));
    if (area.empty()) return;
    if (m_phase == Phase::Erasing && fastBlit(screenRectOf(area), visible)) {
        m_pendingRect.add(area);  // Qt repaints it in grey when the pen rests
        inkbridge::flush();
        return;
    }
    QRect ir((int)(m_ox + area.x0 * m_scale) - 4, (int)(m_oy + area.y0 * m_scale) - 4,
             (int)((area.x1 - area.x0) * m_scale) + 8, (int)((area.y1 - area.y0) * m_scale) + 8);
    update(ir);
}

// Erase along the part of the eraser path not processed yet and repaint the
// area of the strokes that changed.
void PageCanvas::eraseStep() {
    m_eraseClock.restart();
    Editor *ed = m_backend ? m_backend->editor() : nullptr;
    if (!ed || m_path.empty() || m_eraseFrom >= m_path.size()) return;
    size_t page = (size_t)m_backend->pageIndex(), layer = m_backend->layer();
    std::vector<PointF> seg(m_path.begin() + (long)(m_eraseFrom ? m_eraseFrom - 1 : 0), m_path.end());
    m_eraseFrom = m_path.size();
    const auto &strokes = m_backend->page()->layers[layer].strokes;
    std::vector<StrokePtr> before = strokes;
    float radius = eraseRadius();
    int n = m_eraseKind == QLatin1String("erase") ? ed->erase_strokes(page, layer, seg, radius)
                                                  : ed->erase_area(page, layer, seg, radius);
    if (!n) return;
    // strokes that are gone (erased, or replaced by pieces inside their old bounds)
    const auto &after = m_backend->page()->layers[layer].strokes;
    RectF changed;
    for (const StrokePtr &sp : before)
        if (std::find(after.begin(), after.end(), sp) == after.end()) changed.add(sp->bounds());
    m_pendingSave = true;
    rerenderRegion(changed, false);
    if (fastBlit(screenRectOf(changed), m_cursorVisible)) {
        inkbridge::flush();
        m_pendingRect.add(changed);  // Qt repaints it (anti-aliased) when the pen rests
    } else {
        rerenderRegion(changed, true);
    }
}

// Touch handling. Qt reports pen, fingers and palm alike as touch points
// without pressure, so each point is matched to the InkView touch slot at the
// same screen position, which says pen (devtype 2) or finger (1).
// On the device only the pen draws: a new touch is held back until it is
// known to be the pen; finger/palm touches are dropped (a palm cannot be told
// apart from a finger), and a pen that lands while a palm rests on the screen
// is followed instead. Without InkView (emulator) all touches draw.
void PageCanvas::startTouch(const QEventPoint &pt) {
    m_trackId = pt.id();
    m_touchPen = PenInfo();
    m_typeKnown = false;
    m_ignoreTouch = false;
    m_held.clear();
    m_probe.clear();
    m_forceMode.clear();
    m_buffering = inkbridge::available();
    if (m_backend) qInfo() << "touch begin" << m_backend->mode() << pt.position() << (m_buffering ? "held" : "");
    classify(pt);
    if (m_ignoreTouch) return;
    if (m_buffering) m_held.push_back(pt.position());
    else begin(pt.position(), m_touchPen.valid && m_touchPen.devtype == 2 ? std::max(0.05f, m_touchPen.pressure) : 0.7f);
}

void PageCanvas::classify(const QEventPoint &pt) {
    const QPointF sp = pt.scenePosition();
    PenInfo info = inkbridge::penAt((float)sp.x(), (float)sp.y());
    if (!info.valid) return;
    m_touchPen = info;
    {
        QString k = QStringLiteral("dev%1/f%2/%3/%4/%5").arg(info.devtype).arg(info.flags).arg(info.w9).arg(info.w10).arg(info.w11);
        if (!m_probe.contains(k)) m_probe += (m_probe.isEmpty() ? QString() : QStringLiteral(" ")) + k;
    }
    if (m_typeKnown) return;
    m_typeKnown = true;
    if (info.devtype == 2) {
        if (!m_penSeen) {
            m_penSeen = true;
            emit penSeenChanged();
        }
        // side button (flags bit 0x20000, seen in the v6 log) held at pen-down: erase
        if ((info.flags & 0x20000) && m_buffering) {
            m_forceMode = m_backend ? m_backend->lastEraser() : QStringLiteral("eraseArea");
            qInfo() << "side button: erasing with" << m_forceMode;
        }
        if (m_buffering) {
            // replay what was held back
            m_buffering = false;
            float pr = std::max(0.05f, info.pressure);
            if (!m_held.empty()) {
                begin(m_held.front(), pr);
                for (size_t i = 1; i < m_held.size(); i++) move(m_held[i], pr);
            }
            m_held.clear();
        }
    } else {
        qInfo() << "touch rejected: devtype" << info.devtype << "slot" << info.slot;
        if (!m_buffering) cancelStroke();
        m_buffering = false;
        m_held.clear();
        m_ignoreTouch = true;
    }
}

void PageCanvas::touchEvent(QTouchEvent *e) {
    e->accept();
    for (const QEventPoint &pt : e->points()) {
        const bool released = pt.state() == QEventPoint::Released || e->type() == QEvent::TouchCancel;
        if (pt.id() != m_trackId) {
            // start following a new point if nothing is followed, or if the
            // followed point is a rejected palm and this one may be the pen
            if (pt.state() == QEventPoint::Pressed && (m_trackId < 0 || m_ignoreTouch)) startTouch(pt);
            continue;
        }
        if (!released) classify(pt);  // InkView has no data at lift-off
        if (m_ignoreTouch) {
            if (released) m_trackId = -1;
            continue;
        }
        float pressure = m_touchPen.valid && m_touchPen.devtype == 2 ? std::max(0.05f, m_touchPen.pressure) : 0.7f;
        if (m_buffering) {
            if (!released) m_held.push_back(pt.position());
            else {
                qInfo() << "touch dropped: type unknown," << m_held.size() << "points";
                m_held.clear();
                m_buffering = false;
                m_trackId = -1;
            }
            continue;
        }
        if (released) {
            if (e->type() != QEvent::TouchCancel) move(pt.position(), pressure);
            end();
            m_trackId = -1;
        } else {
            move(pt.position(), pressure);
        }
    }
    if (e->type() == QEvent::TouchEnd || e->type() == QEvent::TouchCancel) {
        if (!m_probe.isEmpty()) qInfo() << "touch words:" << m_probe;
        m_probe.clear();
        if (m_trackId >= 0 && !m_ignoreTouch && !m_buffering && m_phase != Phase::Idle) end();
        m_trackId = -1;
        m_ignoreTouch = false;
        m_buffering = false;
        m_held.clear();
    }
}

void PageCanvas::cancelStroke() {
    if (m_phase == Phase::Idle) return;
    qInfo() << "touch rejected as palm after start";
    if (m_phase == Phase::Erasing && m_backend && m_backend->editor()) {
        m_backend->editor()->end_group();
        moveCursor(QPointF(), false);
    }
    m_stroke.reset();
    m_path.clear();
    m_phase = Phase::Idle;
    update();  // repaint over any live ink already on screen
    if (m_pendingSave || !m_pendingRect.empty()) m_settle.start();
}

void PageCanvas::mousePressEvent(QMouseEvent *e) { begin(e->position(), 0.7f); }
void PageCanvas::mouseMoveEvent(QMouseEvent *e) { move(e->position(), 0.7f); }
void PageCanvas::mouseReleaseEvent(QMouseEvent *e) { move(e->position(), 0.7f); end(); }
