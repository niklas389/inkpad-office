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
        update(itemRectOf(m_pendingRect).adjusted(-4, -4, 4, 4));
    }
    m_pendingRect = RectF{};
    if (m_pendingSave && m_backend) m_backend->edited(false);
    m_pendingSave = false;
    if (m_backend) m_backend->penBusy = m_phase != Phase::Idle;
    qInfo() << "settled (repaint queued, saved) in" << t.elapsed() << "ms";
}

void PageCanvas::setBackend(NotesBackend *b) {
    if (m_backend == b) return;
    if (m_backend) disconnect(m_backend, nullptr, this, nullptr);
    m_backend = b;
    if (b) {
        connect(b, &NotesBackend::pageChanged, this, &PageCanvas::rerenderAll);
        connect(b, &NotesBackend::documentChanged, this, [this] {
            m_zoom = 1;
            emit zoomChanged();
            rerenderAll();
        });
        connect(b, &NotesBackend::contentChanged, this, &PageCanvas::rerenderAll);
        connect(b, &NotesBackend::selectionChanged, this, [this] { update(); });
    }
    emit backendChanged();
    rerenderAll();
}

void PageCanvas::geometryChange(const QRectF &n, const QRectF &o) {
    QQuickPaintedItem::geometryChange(n, o);
    if (n.size() != o.size()) rerenderAll();
}

void PageCanvas::updateGeometry() {
    Page *p = m_backend ? m_backend->page() : nullptr;
    float pw = p ? p->width : 1404, ph = p ? p->height : 1872;
    if (width() <= 0 || height() <= 0) return;
    m_fit = std::min((float)width() / pw, (float)height() / ph);
    m_scale = m_fit * m_zoom;
    clampView();
}

// Keep the page covering the view when zoomed, centred when it is smaller.
void PageCanvas::clampView() {
    Page *p = m_backend ? m_backend->page() : nullptr;
    float pw = (p ? p->width : 1404) * m_scale, ph = (p ? p->height : 1872) * m_scale;
    float w = (float)width(), h = (float)height();
    m_ox = pw <= w ? (w - pw) / 2 : std::clamp(m_ox, w - pw, 0.0f);
    m_oy = ph <= h ? 0 : std::clamp(m_oy, h - ph, 0.0f);
    m_ox = std::round(m_ox);
    m_oy = std::round(m_oy);
}

QRect PageCanvas::itemRectOf(const RectF &r) const {
    return QRectF(QPointF(m_ox + r.x0 * m_scale, m_oy + r.y0 * m_scale),
                  QPointF(m_ox + r.x1 * m_scale, m_oy + r.y1 * m_scale)).toAlignedRect();
}

void PageCanvas::setZoom(float zoom, QPointF itemAnchor, QPointF pageAnchor) {
    m_zoom = std::clamp(zoom, 1.0f, 4.0f);
    m_scale = m_fit * m_zoom;
    m_ox = (float)itemAnchor.x() - (float)pageAnchor.x() * m_scale;
    m_oy = (float)itemAnchor.y() - (float)pageAnchor.y() * m_scale;
    clampView();
    emit zoomChanged();
    rerenderAll();
}

void PageCanvas::refreshScreen() {
    if (m_pendingSave || !m_pendingRect.empty()) settle();
    rerenderAll();
    if (!inkbridge::available()) return;
    // let Qt draw the repaint first, then refresh the whole panel
    QTimer::singleShot(500, this, [] { inkbridge::full_update(); });
}

void PageCanvas::resetZoom() {
    setZoom(1, QPointF(), QPointF());
}

QPointF PageCanvas::toPage(QPointF item) const {
    return {(item.x() - m_ox) / m_scale, (item.y() - m_oy) / m_scale};
}

QPointF PageCanvas::toScreen(float px, float py) const {
    return mapToScene(QPointF(m_ox + px * m_scale, m_oy + py * m_scale));
}


void PageCanvas::rerenderAll() {
    m_settle.stop();
    m_pendingRect = RectF{};
    if (m_pendingSave) m_settle.start();  // everything is drawn anew, but not saved
    updateGeometry();
    Page *p = m_backend ? m_backend->page() : nullptr;
    if (!p || width() < 1 || height() < 1) {
        m_img = QImage();
        update();
        return;
    }
    QElapsedTimer t;
    t.start();
    if (m_img.size() != QSize((int)width(), (int)height()))
        m_img = QImage((int)width(), (int)height(), QImage::Format_Grayscale8);
    renderItemRect(m_img.rect());
    qInfo() << "page rendered in" << t.elapsed() << "ms, zoom" << m_zoom;
    update();
}

// Render the part of the view in item pixel rect `ir` into m_img: the page
// at the current scale, a grey surround outside the page.
void PageCanvas::renderItemRect(QRect ir) {
    Page *p = m_backend ? m_backend->page() : nullptr;
    ir = ir.intersected(m_img.rect());
    if (!p || ir.isEmpty()) return;
    for (int y = ir.top(); y <= ir.bottom(); y++) memset(m_img.scanLine(y) + ir.left(), 0xd8, (size_t)ir.width());
    QRect pr = ir.intersected(itemRectOf(RectF{0, 0, p->width, p->height}));
    if (pr.isEmpty()) return;
    GrayImage g(pr.width(), pr.height());
    RectF view{(pr.left() - m_ox) / m_scale, (pr.top() - m_oy) / m_scale,
               (pr.right() + 1 - m_ox) / m_scale, (pr.bottom() + 1 - m_oy) / m_scale};
    render_page(*p, g, view, m_scale);
    if (m_backend->hasBackground(*p)) {
        // PDF background for the whole view, cached until page/zoom/pan change
        const QString key = QStringLiteral("%1/%2/%3/%4/%5x%6").arg(QString::fromStdString(p->id)).arg(m_scale).arg(m_ox).arg(m_oy)
                                .arg(m_img.width()).arg(m_img.height()) + m_backend->backgroundKey(*p);
        if (key != m_bgKey) {
            QElapsedTimer t;
            t.start();
            QRect pageItem = itemRectOf(RectF{0, 0, p->width, p->height}).intersected(m_img.rect());
            m_bg = QImage(m_img.size(), QImage::Format_Grayscale8);
            m_bg.fill(255);
            QImage part(pageItem.size(), QImage::Format_Grayscale8);
            part.fill(255);
            m_backend->applyBackground(*p, m_scale, pageItem.translated(-(int)m_ox, -(int)m_oy), part.bits(), (int)part.bytesPerLine());
            for (int y = 0; y < part.height(); y++)
                memcpy(m_bg.scanLine(pageItem.top() + y) + pageItem.left(), part.constScanLine(y), (size_t)part.width());
            m_bgKey = key;
            qInfo() << "page background rendered in" << t.elapsed() << "ms";
        }
        for (int y = 0; y < g.height; y++) {
            uchar *row = &g.px[(size_t)y * g.width];
            const uchar *b = m_bg.constScanLine(pr.top() + y) + pr.left();
            for (int x = 0; x < g.width; x++) row[x] = (uchar)((row[x] * b[x] + 127) / 255);
        }
    }
    for (int y = 0; y < g.height; y++)
        memcpy(m_img.scanLine(pr.top() + y) + pr.left(), &g.px[(size_t)y * g.width], (size_t)g.width);
}

void PageCanvas::rerenderRegion(const RectF &r, bool repaint) {
    if (m_img.isNull() || r.empty()) return;
    QRect ir = itemRectOf(r).adjusted(-2, -2, 2, 2);
    renderItemRect(ir);
    if (repaint) update(ir);
}

void PageCanvas::paint(QPainter *painter) {
    if (m_img.isNull()) return;
    painter->drawImage(QPointF(0, 0), m_img);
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
        // resize handle: drag with the pen, scales about the top-left corner
        painter->setPen(Qt::NoPen);
        painter->setBrush(Qt::black);
        const QRectF h = handleRect();
        painter->drawRect(h.adjusted(8, 8, -8, -8));
    }
    // planner links: a chip next to the linked strokes; a tap opens the planner
    if (m_backend) {
        const QVariantList links = m_backend->links();
        QFont f = painter->font();
        f.setPixelSize(24);
        painter->setFont(f);
        painter->setRenderHint(QPainter::Antialiasing, true);
        for (const auto &c : chipRects()) {
            const QVariantMap l = links.value(c.first).toMap();
            const QRectF lr = l.value(QStringLiteral("rect")).toRectF();
            painter->setPen(QPen(Qt::black, 2, Qt::DotLine));
            painter->setBrush(Qt::NoBrush);
            painter->drawLine(QPointF(m_ox + lr.left() * m_scale, m_oy + lr.bottom() * m_scale + 6),
                              QPointF(m_ox + lr.right() * m_scale, m_oy + lr.bottom() * m_scale + 6));
            painter->setPen(QPen(Qt::black, 2));
            painter->setBrush(Qt::white);
            painter->drawRoundedRect(c.second, 8, 8);
            // small arrow, then the label
            const QPointF a(c.second.left() + 14, c.second.center().y());
            painter->drawLine(a + QPointF(-4, 6), a + QPointF(6, -4));
            painter->drawLine(a + QPointF(0, -4), a + QPointF(6, -4));
            painter->drawLine(a + QPointF(6, 2), a + QPointF(6, -4));
            painter->drawText(c.second.adjusted(28, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft,
                              l.value(QStringLiteral("label")).toString());
        }
    }
}

QRectF PageCanvas::handleRect() const {
    if (!m_backend || !m_backend->hasSelection() || !m_backend->editor()) return QRectF();
    RectF b = m_backend->editor()->selection_bounds(m_backend->selection());
    return QRectF(m_ox + b.x1 * m_scale + 6 - 22, m_oy + b.y1 * m_scale + 6 - 22, 44, 44);
}

QVector<QPair<int, QRectF>> PageCanvas::chipRects() const {
    QVector<QPair<int, QRectF>> out;
    if (!m_backend) return out;
    const QVariantList links = m_backend->links();
    QFont f;
    f.setPixelSize(24);
    const QFontMetricsF fm(f);
    for (int i = 0; i < links.size(); i++) {
        const QVariantMap l = links[i].toMap();
        const QRectF lr = l.value(QStringLiteral("rect")).toRectF();
        const qreal w = std::min<qreal>(width() * 0.6, fm.horizontalAdvance(l.value(QStringLiteral("label")).toString()) + 40);
        qreal x = m_ox + lr.right() * m_scale + 12;
        if (x + w > width() - 4) x = std::max<qreal>(4, m_ox + lr.left() * m_scale - w - 12);
        qreal y = std::clamp<qreal>(m_oy + lr.top() * m_scale, 4, std::max<qreal>(4, height() - 48));
        QRectF r(x, y, w, 44);
        // several links on the same strokes: stack the chips
        for (bool moved = true; moved;) {
            moved = false;
            for (const auto &o : out)
                if (o.second.intersects(r)) { r.moveTop(o.second.bottom() + 8); moved = true; }
        }
        out.push_back({i, r});
    }
    return out;
}

int PageCanvas::chipAt(QPointF p) const {
    for (const auto &c : chipRects())
        if (c.second.adjusted(-8, -8, 8, 8).contains(p)) return c.first;
    return -1;
}

void PageCanvas::liveSegment(float ax, float ay, float bx, float by, float widthPage) {
    if (!m_fastInk || !inkbridge::available()) return;
    QPointF a = toScreen(ax, ay), b = toScreen(bx, by);
    QElapsedTimer t;
    t.start();
    inkbridge::draw_segment((int)std::lround(a.x()), (int)std::lround(a.y()), (int)std::lround(b.x()),
                            (int)std::lround(b.y()), std::max(1, (int)std::lround(widthPage * m_scale)));
    scheduleFlush();
    m_statDrawNs += t.nsecsElapsed();
}

// Segments drawn while more pen events wait in the queue share one
// DynamicUpdateBW: the update runs once the queue is drained, or at the latest
// every 20 ms, so a slow display update does not hold back the input.
void PageCanvas::scheduleFlush() {
    if (!m_flushClock.isValid()) m_flushClock.start();
    if (m_flushClock.elapsed() >= 20) {
        inkbridge::flush();
        m_flushClock.restart();
        return;
    }
    if (m_flushQueued) return;
    m_flushQueued = true;
    QTimer::singleShot(0, this, [this] {
        m_flushQueued = false;
        inkbridge::flush();
        m_flushClock.restart();
    });
}

void PageCanvas::begin(QPointF itemPos, float pressure) {
    if (!m_backend || !m_backend->editor()) return;
    if (!m_backend->canEdit()) return;  // the tool bar says why
    m_backend->penBusy = true;
    m_settle.stop();  // keep deferring while the user keeps writing
    QPointF pp = toPage(itemPos);
    const QString mode = m_forceMode.isEmpty() ? m_backend->mode() : m_forceMode;
    m_path.clear();
    m_clock.start();
    if (mode == QLatin1String("draw")) {
        m_phase = Phase::Drawing;
        m_statEvents = 0;
        m_statMaxGap = 0;
        m_statDrawNs = 0;
        m_stroke = std::make_shared<Stroke>();
        m_stroke->tool = m_backend->toolEnum();
        m_stroke->width = m_backend->strokeWidth();
        m_stroke->created_ms = now_ms();
        m_backend->prepareStroke(*m_stroke);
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
            if (handleRect().adjusted(-10, -10, 10, 10).contains(itemPos)) {
                m_phase = Phase::Scaling;
                m_scaleFrom = b;
                m_moveStart = m_moveLast = pp;
                return;
            }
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
        m_statEvents++;
        const float gap = std::hypot(s.x - last.x, s.y - last.y);
        if (gap < 0.75f) return;
        m_statMaxGap = std::max(m_statMaxGap, gap);
        if (m_stroke->tool != Tool::Highlighter) {
            float w = m_stroke->width;
            if (m_stroke->wide_pressure && m_stroke->tool == Tool::Ballpoint) w *= 0.4f + 1.2f * pressure;
            else if (m_stroke->tool == Tool::Ballpoint || m_stroke->tool == Tool::Pencil) w *= 0.6f + 0.4f * pressure;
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
    case Phase::Scaling:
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
        m_backend->prepareStroke(*m_stroke);
        ed->add_stroke(page, layer, m_stroke);
        m_stroke.reset();
        if (m_fastInk && inkbridge::available()) {
            // ink is already on screen: update the page image now (cheap, no
            // screen refresh) and leave the Qt repaint and saving for later
            rerenderRegion(r, false);
            m_pendingRect.add(r);
            m_pendingSave = true;
            inkbridge::flush();
            qInfo() << "stroke committed:" << n << "samples," << m_statEvents << "move events in" << m_clock.elapsed()
                    << "ms, largest gap" << m_statMaxGap << "units, drawing" << m_statDrawNs / 1000000 << "ms, pen-up work" << t.elapsed() << "ms";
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
            m_backend->transformSelection(Affine::translate(dx, dy));
        }
        break;
    }
    case Phase::Scaling: {
        // uniform scale about the top-left corner; the handle follows the pen
        const RectF &b = m_scaleFrom;
        const float span = std::max(1.0f, (b.x1 - b.x0) + (b.y1 - b.y0));
        const float now = (float)(m_moveLast.x() - b.x0) + (float)(m_moveLast.y() - b.y0);
        const float f = std::clamp(now / span, 0.1f, 10.0f);
        if (std::fabs(f - 1) > 0.01f) {
            m_backend->transformSelection(Affine::scale(f, b.x0, b.y0));
            update();
        }
        break;
    }
    case Phase::Idle:
        break;
    }
    m_path.clear();
    m_phase = Phase::Idle;
    if (m_pendingSave || !m_pendingRect.empty()) m_settle.start();
    else m_backend->penBusy = false;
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
    const float rc = eraseRadius() * m_scale;
    const QPointF cc = toScreen((float)m_cursor.x(), (float)m_cursor.y());
    const int dx = (int)std::lround(o.x()), dy = (int)std::lround(o.y());
    for (int sy = sr.top(); sy <= sr.bottom(); sy++) {
        unsigned char *row = fb->addr + (size_t)sy * fb->stride;
        const int iy = sy - dy;
        if (iy < 0 || iy >= m_img.height()) continue;
        const uchar *src = m_img.constScanLine(iy);
        for (int sx = sr.left(); sx <= sr.right(); sx++) {
            const int ix = sx - dx;
            unsigned char v = (ix >= 0 && ix < m_img.width()) ? src[ix] : 255;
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
    update(itemRectOf(area).adjusted(-4, -4, 4, 4));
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

bool PageCanvas::penDrawing() const {
    return m_trackId >= 0 && !m_ignoreTouch && m_typeKnown && m_touchPen.devtype == 2;
}

// Two-finger pinch/pan. Engages only after the fingers moved clearly (a
// resting palm does not zoom), never while the pen draws. The new view is
// applied when a finger lifts; meanwhile a black-and-white preview is drawn
// through the fast path.
bool PageCanvas::handleGesture(QTouchEvent *e) {
    for (const QEventPoint &pt : e->points()) {
        if (pt.state() == QEventPoint::Pressed) {
            // movement counts from when the latest finger landed
            for (auto &v : m_pts) v.first = v.second;
            m_pts[pt.id()] = {pt.position(), pt.position()};
        }
        else if (pt.state() == QEventPoint::Updated && m_pts.contains(pt.id())) m_pts[pt.id()].second = pt.position();
    }
    const bool allUp = e->type() == QEvent::TouchEnd || e->type() == QEvent::TouchCancel;
    auto ratioAndMid = [this](float &ratio, QPointF &midS, QPointF &midC) {
        const auto a = m_pts.value(m_g1), b = m_pts.value(m_g2);
        float ds = std::max(20.0, std::hypot(a.first.x() - b.first.x(), a.first.y() - b.first.y()));
        float dc = std::max(20.0, std::hypot(a.second.x() - b.second.x(), a.second.y() - b.second.y()));
        ratio = dc / ds;
        midS = (a.first + b.first) / 2;
        midC = (a.second + b.second) / 2;
    };
    if (!m_gestureOn && m_pts.size() >= 2 && !penDrawing() && !allUp) {
        auto it = m_pts.constBegin();
        m_g1 = it.key();
        m_g2 = (++it).key();
        float ratio;
        QPointF ms, mc;
        ratioAndMid(ratio, ms, mc);
        if (std::fabs(ratio - 1) > 0.12f || std::hypot(mc.x() - ms.x(), mc.y() - ms.y()) > 50) {
            m_gestureOn = true;
            qInfo() << "pinch/pan gesture";
            if (m_phase != Phase::Idle) cancelStroke();
            m_held.clear();
            m_buffering = false;
            m_ignoreTouch = true;
            m_previewClock.start();
        }
    }
    bool consumed = m_gestureOn;
    if (m_gestureOn) {
        float ratio;
        QPointF ms, mc;
        ratioAndMid(ratio, ms, mc);
        bool ended = allUp;
        for (const QEventPoint &pt : e->points())
            if ((pt.id() == m_g1 || pt.id() == m_g2) && pt.state() == QEventPoint::Released) ended = true;
        if (ended) {
            m_gestureOn = false;
            setZoom(m_zoom * ratio, mc, toPage(ms));
        } else if (m_previewClock.elapsed() > 150) {
            previewGesture(ratio, ms, mc);
            m_previewClock.restart();
        }
    }
    for (const QEventPoint &pt : e->points())
        if (pt.state() == QEventPoint::Released) m_pts.remove(pt.id());
    if (allUp) m_pts.clear();
    return consumed;
}

void PageCanvas::previewGesture(float ratio, QPointF midS, QPointF midC) {
    const inkbridge::Framebuffer *fb = m_fastInk ? inkbridge::framebuffer() : nullptr;
    if (!fb || m_img.isNull()) return;
    float r = std::clamp(m_zoom * ratio, 1.0f, 4.0f) / m_zoom;
    const QPointF o = mapToScene(QPointF(0, 0));
    const int dx = (int)std::lround(o.x()), dy = (int)std::lround(o.y());
    QRect sr = QRect(dx, dy, m_img.width(), m_img.height()).intersected(QRect(0, 0, fb->width, fb->height));
    const float inv = 1.0f / r;
    for (int sy = sr.top(); sy <= sr.bottom(); sy++) {
        unsigned char *row = fb->addr + (size_t)sy * fb->stride;
        const int iy = (int)std::floor(midS.y() + (sy - dy + 0.5 - midC.y()) * inv);
        const uchar *src = iy >= 0 && iy < m_img.height() ? m_img.constScanLine(iy) : nullptr;
        for (int sx = sr.left(); sx <= sr.right(); sx++) {
            const int ix = (int)std::floor(midS.x() + (sx - dx + 0.5 - midC.x()) * inv);
            row[sx] = src && ix >= 0 && ix < m_img.width() ? src[ix] : 0xd8;
        }
    }
    inkbridge::mark(sr.x(), sr.y(), sr.width(), sr.height());
    inkbridge::flush();
}

void PageCanvas::touchEvent(QTouchEvent *e) {
    // A short tap with a finger follows a link; the pen writes, unless the page
    // is view only. A hand laid down while writing is no tap.
    const bool one = e->points().size() == 1;
    if (e->type() == QEvent::TouchBegin) {
        m_linkTap = one && m_phase == Phase::Idle && m_backend && m_backend->isVaultNotebook() &&
                    (!m_lastPen.isValid() || m_lastPen.elapsed() > 1500);
        if (one) m_linkPos = e->points().first().position();
        m_linkClock.start();
    } else if (!one || e->type() == QEvent::TouchCancel ||
               std::hypot(e->points().first().position().x() - m_linkPos.x(), e->points().first().position().y() - m_linkPos.y()) > 20) {
        m_linkTap = false;
    }
    handleTouch(e);
    const bool pen = m_touchPen.valid && m_touchPen.devtype == 2;
    if (pen) m_lastPen.start();
    if (e->type() != QEvent::TouchEnd || !m_linkTap) return;
    m_linkTap = false;
    if (m_linkClock.elapsed() < 600 && (!m_backend->canEdit() || (inkbridge::available() && !pen))) m_backend->followLinkAt(toPage(m_linkPos));
}

void PageCanvas::handleTouch(QTouchEvent *e) {
    e->accept();
    // a single touch (finger or pen) on a link chip opens the planner on release
    if (e->type() == QEvent::TouchBegin && e->points().size() == 1 && m_phase == Phase::Idle) {
        m_chipTap = chipAt(e->points().first().position());
        m_chipPos = e->points().first().position();
        m_chipClock.start();
    }
    if (m_chipTap >= 0) {
        if (e->points().size() > 1) m_chipTap = -1;
        else if (e->type() == QEvent::TouchEnd) {
            const int i = m_chipTap;
            m_chipTap = -1;
            const QPointF p = e->points().first().position();
            if (chipAt(p) == i && m_chipClock.elapsed() < 800 && std::hypot(p.x() - m_chipPos.x(), p.y() - m_chipPos.y()) < 30) {
                qInfo() << "open link" << i;
                m_backend->openLink(i);
            }
            return;
        } else if (e->type() == QEvent::TouchCancel) {
            m_chipTap = -1;
            return;
        } else {
            return;
        }
    }
    if (handleGesture(e)) {
        if (e->type() == QEvent::TouchEnd || e->type() == QEvent::TouchCancel) {
            m_trackId = -1;
            m_ignoreTouch = false;
        }
        return;
    }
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
    else if (m_backend) m_backend->penBusy = false;
}

void PageCanvas::mousePressEvent(QMouseEvent *e) {
    m_chipTap = chipAt(e->position());
    if (m_chipTap < 0) begin(e->position(), 0.7f);
}
void PageCanvas::mouseMoveEvent(QMouseEvent *e) {
    if (m_chipTap < 0) move(e->position(), 0.7f);
}
void PageCanvas::mouseReleaseEvent(QMouseEvent *e) {
    if (m_chipTap >= 0) {
        if (chipAt(e->position()) == m_chipTap) m_backend->openLink(m_chipTap);
        m_chipTap = -1;
        return;
    }
    move(e->position(), 0.7f);
    end();
}
