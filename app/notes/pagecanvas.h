// Page view and pen input. Live ink is drawn straight to the screen through
// InkView (fast black-and-white update); when the pen lifts, the stroke is
// committed to the notebook and the page image is re-rendered in grey.
#pragma once
#include <QElapsedTimer>
#include <QImage>
#include <QQuickPaintedItem>
#include <QTimer>
#include <QMap>
#include <QVector>
#include <vector>

#include "inkcore/model.h"

#include "inkbridge.h"
#include "notesbackend.h"

class PageCanvas : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(NotesBackend *backend READ backend WRITE setBackend NOTIFY backendChanged)
    Q_PROPERTY(bool penSeen READ penSeen NOTIFY penSeenChanged)
    Q_PROPERTY(bool fastInk READ fastInk WRITE setFastInk NOTIFY fastInkChanged)
    Q_PROPERTY(float zoom READ zoom NOTIFY zoomChanged)

public:
    explicit PageCanvas(QQuickItem *parent = nullptr);
    NotesBackend *backend() const { return m_backend; }
    void setBackend(NotesBackend *b);
    bool penSeen() const { return m_penSeen; }
    bool fastInk() const { return m_fastInk; }
    void setFastInk(bool v) { m_fastInk = v; emit fastInkChanged(); }

    float zoom() const { return m_zoom; }
    Q_INVOKABLE void resetZoom();
    Q_INVOKABLE void refreshScreen();  // full e-ink refresh against ghosting

    void paint(QPainter *p) override;

signals:
    void backendChanged();
    void penSeenChanged();
    void fastInkChanged();
    void zoomChanged();

protected:
    void handleTouch(QTouchEvent *e);
    void touchEvent(QTouchEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;   // desktop / offscreen testing
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void geometryChange(const QRectF &n, const QRectF &o) override;

private:
    enum class Phase { Idle, Drawing, Erasing, Lasso, Moving, Scaling };
    void rerenderAll();
    void rerenderRegion(const inkcore::RectF &r, bool repaint = true);
    void settle();  // pen idle: show grey ink through Qt, save, update buttons
    void updateGeometry();
    void clampView();
    void setZoom(float zoom, QPointF itemAnchor, QPointF pageAnchor);
    void renderItemRect(QRect itemRect);
    QRect itemRectOf(const inkcore::RectF &r) const;
    QPointF toPage(QPointF item) const;
    QPointF toScreen(float px, float py) const;
    void begin(QPointF itemPos, float pressure);
    void move(QPointF itemPos, float pressure);
    void end();
    void cancelStroke();
    void eraseStep();
    bool fastBlit(QRect screenRect, bool ring);
    QRect screenRectOf(const inkcore::RectF &r) const;
    float eraseRadius() const;
    void moveCursor(QPointF pagePos, bool visible = true);
    QRectF handleRect() const;          // lasso resize handle (item coordinates)
    QVector<QPair<int, QRectF>> chipRects() const;  // link chips (item coordinates)
    int chipAt(QPointF itemPos) const;
    int m_chipTap = -1;                 // link chip under the current touch
    QPointF m_chipPos;
    QElapsedTimer m_chipClock;          // a palm resting on a chip is not a tap
    // a finger's tap on a link of a FineNotes page
    bool m_linkTap = false;
    QPointF m_linkPos;
    QElapsedTimer m_linkClock, m_lastPen;
    inkcore::RectF m_scaleFrom;         // selection bounds when resizing started
    void scheduleFlush();               // one screen update for a burst of segments
    bool m_flushQueued = false;
    QElapsedTimer m_flushClock;
    // per-stroke input statistics (log): event count, largest gap between samples
    int m_statEvents = 0;
    float m_statMaxGap = 0;
    qint64 m_statDrawNs = 0;
    void liveSegment(float ax, float ay, float bx, float by, float widthPage);

    NotesBackend *m_backend = nullptr;
    QImage m_img;  // the view (item size, Grayscale8): page at m_scale, grey around it
    QImage m_bg;      // PDF background of the view (item size), see m_bgKey
    QString m_bgKey;
    float m_fit = 1, m_zoom = 1;  // m_scale = m_fit * m_zoom
    float m_scale = 1, m_ox = 0, m_oy = 0;  // item = page * m_scale + (m_ox, m_oy)
    bool m_penSeen = false;
    bool m_fastInk = true;
    bool m_ignoreTouch = false;
    bool m_typeKnown = false;    // pen/finger decided for the current touch
    PenInfo m_touchPen;          // last valid InkView sample of the current touch
    int m_trackId = -1;          // Qt touch point being followed, -1 if none
    bool m_buffering = false;    // pen in use, type of this touch not known yet: hold points
    std::vector<QPointF> m_held;
    QString m_forceMode;         // mode for this touch set by the pen side button
    QString m_eraseKind;
    size_t m_eraseFrom = 0;      // first path point not yet erased along
    QElapsedTimer m_eraseClock;
    int m_eraseIntervalMs = qEnvironmentVariableIntValue("INKNOTES_ERASE_MS") > 0 ? qEnvironmentVariableIntValue("INKNOTES_ERASE_MS") : 30;
    bool m_cursorVisible = false;
    QPointF m_cursor;            // eraser circle centre, page coordinates         // eraser of the current Erasing phase
    QString m_probe;             // distinct raw flag words seen in this touch (side button probe) // held item positions while buffering
    void startTouch(const QEventPoint &pt);
    bool penDrawing() const;
    bool handleGesture(QTouchEvent *e);  // true while a pinch/pan owns the touches
    void previewGesture(float ratio, QPointF midS, QPointF midC);
    QMap<int, QPair<QPointF, QPointF>> m_pts;  // all touch points down: start, current (item)
    bool m_gestureOn = false;
    int m_g1 = -1, m_g2 = -1;
    QElapsedTimer m_previewClock;
    void classify(const QEventPoint &pt);
    Phase m_phase = Phase::Idle;
    std::shared_ptr<inkcore::Stroke> m_stroke;
    std::vector<inkcore::PointF> m_path;  // eraser path or lasso polygon (page units)
    QPointF m_moveStart, m_moveLast;
    QElapsedTimer m_clock;
    // Pen-up work (Qt repaint = slow e-ink refresh, saving, toolbar updates) is
    // deferred until the pen has been idle, so writing several strokes in a row
    // (a "T") is not slowed down. Live ink stays on screen meanwhile.
    QTimer m_settle;
    inkcore::RectF m_pendingRect;
    bool m_pendingSave = false;
};
