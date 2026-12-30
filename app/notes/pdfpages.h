// PDF backgrounds for imported PDFs (Qt PDF, which the device ships).
#pragma once
#include <QHash>
#include <QImage>
#include <QPointF>
#include <QSizeF>
#include <QString>
#include <memory>

class QPdfDocument;

class PdfPages {
public:
    PdfPages();
    ~PdfPages();
    int pageCount(const QString &file);
    QSizeF pageSize(const QString &file, int page);  // points
    // Part `clip` (pixels) of page `page` scaled to `scaledSize` pixels, Grayscale8.
    QImage render(const QString &file, int page, QSize scaledSize, QRect clip);

    // The link at `at` (points from the page's top left): a page of the same file, or a web address.
    struct Link { int page = -1; QString url; };
    Link linkAt(const QString &file, int page, QPointF at);

private:
    QPdfDocument *doc(const QString &file);
    QHash<QString, QPdfDocument *> m_docs;
};

// Multiply a background into ink rendered on white: out = ink * bg / 255.
void multiplyInto(uchar *ink, int inkStride, const QImage &bg, int w, int h);
