#include "themeicons.h"

#include <QHash>
#include <QImageReader>
#include <QMutex>
#include <QPainter>
#include <QtDebug>
#include <cmath>

#include "inkbridge.h"

extern "C" {
struct ibitmap_s { unsigned short width, height, depth, scanline; unsigned char data[]; };
struct ibitmap_s *GetResource(const char *name, const struct ibitmap_s *deflt);
}

// App icon name -> theme resource names to try, in order (names from Line.pbt).
// App icon name -> theme resource names to try, in order (names and looks
// checked against /ebrmain/themes/Line.pbt; a leading '>' mirrors the image).
static const QHash<QString, QStringList> &themeNames() {
    static const QHash<QString, QStringList> m = {
        {"home", {"home"}},
        {"library", {"back"}},
        {"undo", {"pen_undo"}},
        {"redo", {"pen_redo"}},
        {"refresh", {"refresh"}},
        {"fit", {"zoom_fit_full_page"}},
        {"prev", {"back"}},
        {"next", {">back"}},
        {"addpage", {"add_page"}},
        {"ballpoint", {"pen_tool"}},
        {"pencil", {"pencil"}},
        {"marker", {"marker_tool"}},
        {"highlighter", {"marker"}},
        {"calligraphy", {"calligraphic"}},
        {"erase", {"eraser"}},
        {"erasearea", {"eraser_selection"}},
        {"lasso", {"lasso"}},
        {"template", {"note_template"}},
        {"export", {"ctrl_panel_new_notes_export"}},
        {"trash", {"trash"}},
        {"folder", {"folder_s"}},
        {"notebook", {"notepad_note"}},
        {"move", {"folder_open"}},
    };
    return m;
}

static QImage fromIbitmap(const ibitmap_s *b) {
    if (!b || !b->width || !b->height) return QImage();
    // 0x8000 marks an extra alpha plane after the grey rows (seen in Line.pbt;
    // the grey rows are already on white)
    const int depth = b->depth & 0x7fff;
    QImage img(b->width, b->height, QImage::Format_Grayscale8);
    for (int y = 0; y < b->height; y++) {
        const unsigned char *row = b->data + (size_t)y * b->scanline;
        uchar *out = img.scanLine(y);
        for (int x = 0; x < b->width; x++) {
            switch (depth) {
            case 1: out[x] = (row[x >> 3] & (0x80 >> (x & 7))) ? 255 : 0; break;
            case 2: out[x] = (uchar)(((row[x >> 2] >> (6 - 2 * (x & 3))) & 3) * 85); break;
            case 4: out[x] = (uchar)(((row[x >> 1] >> ((x & 1) ? 0 : 4)) & 15) * 17); break;
            case 8: out[x] = row[x]; break;
            case 24: out[x] = (uchar)((row[3 * x] + row[3 * x + 1] + row[3 * x + 2]) / 3); break;
            case 32: {
                // assume BGRA; composite on white
                int a = row[4 * x + 3], g = (row[4 * x] + row[4 * x + 1] + row[4 * x + 2]) / 3;
                out[x] = (uchar)((g * a + 255 * (255 - a)) / 255);
                break;
            }
            default: return QImage();
            }
        }
    }
    return img;
}

QImage ThemeIconProvider::requestImage(const QString &id, QSize *size, const QSize &requested) {
    static QMutex mutex;  // InkView is not known to be thread-safe; images load on a QML thread
    const bool inv = id.endsWith(QLatin1String("/inv"));
    const QString name = inv ? id.left(id.size() - 4) : id;
    QImage img;
    if (inkbridge::available()) {
        QMutexLocker lock(&mutex);
        for (QString t : themeNames().value(name)) {
            const bool mirror = t.startsWith(QLatin1Char('>'));
            if (mirror) t.remove(0, 1);
            img = fromIbitmap(GetResource(t.toLatin1().constData(), nullptr));
            if (mirror && !img.isNull()) img = img.flipped(Qt::Horizontal);
            if (!img.isNull()) {
                static QHash<QString, bool> logged;
                if (!logged.value(t)) {
                    logged[t] = true;
                    qInfo() << "theme icon" << name << "->" << t << img.size();
                }
                break;
            }
        }
    }
    if (img.isNull()) {
        QImageReader r(QStringLiteral(":/notes/icons/%1.svg").arg(name));
        if (requested.isValid()) r.setScaledSize(requested);
        QImage svg = r.read();
        if (svg.isNull()) return QImage();
        // flatten onto white so inversion gives white-on-black
        img = QImage(svg.size(), QImage::Format_Grayscale8);
        img.fill(Qt::white);
        QPainter(&img).drawImage(0, 0, svg);
    }
    if (requested.isValid() && requested != img.size())
        img = img.scaled(requested, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (inv) {
        // pressed/active look of the stock apps: white icon on a black disc
        img.invertPixels();
        const float cx = img.width() / 2.0f, cy = img.height() / 2.0f, r = std::min(cx, cy);
        for (int y = 0; y < img.height(); y++) {
            uchar *row = img.scanLine(y);
            for (int x = 0; x < img.width(); x++) {
                float d = std::hypot(x + 0.5f - cx, y + 0.5f - cy);
                if (d > r) row[x] = 255;
                else if (d > r - 1) row[x] = (uchar)(row[x] + (255 - row[x]) * (d - (r - 1)));
            }
        }
    }
    if (size) *size = img.size();
    return img;
}
