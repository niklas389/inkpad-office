// Page view and pen input. Live ink is drawn straight to the screen through
// InkView (fast black-and-white update); when the pen lifts, the stroke is
// committed to the notebook and the page image is re-rendered in grey.
#pragma once
#include <QElapsedTimer>
#include <QImage>
#include <QQuickPaintedItem>
#include <QTimer>
#include <vector>

#include "inkcore/model.h"

#include "inkbridge.h"
#include "notesbackend.h"

class PageCanvas : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(NotesBackend *backend READ backend WRITE setBackend NOTIFY backendChanged)
    Q_PROPERTY(bool penSeen READ penSeen NOTIFY penSeenChanged)
    Q_PROPERTY(bool fastInk READ fastInk WRITE setFastInk NOTIFY fastInkChanged)

public:
    explicit PageCanvas(QQuickItem *parent = nullptr);
    NotesBackend *backend() const { return m_backend; }
    void setBackend(NotesBackend *b);
    bool penSeen() const { return m_penSeen; }
    bool fastInk() const { return m_fastInk; }
    void setFastInk(bool v) { m_fastInk = v; emit fastInkChanged(); }

    void paint(QPainter *p) override;

signals:
    void backendChanged();
    void penSeenChanged();
    void fastInkChanged();

protected:
    void touchEvent(QTouchEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;   // desktop / offscreen testing
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void geometryChange(const QRectF &n, const QRectF &o) override;

private:
    enum class Phase { Idle, Drawing, Erasing, Lasso, Moving };
    void rerenderAll();
    void rerenderRegion(const inkcore::RectF &r, bool repaint = true);
    void settle();  // pen idle: show grey ink through Qt, save, update buttons
    void updateGeometry();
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
    void liveSegment(float ax, float ay, float bx, float by, float widthPage);

    NotesBackend *m_backend = nullptr;
    QImage m_img;  // page at scale 1, Grayscale8
    float m_scale = 1, m_ox = 0, m_oy = 0;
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
