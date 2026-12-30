#include "pdfpages.h"

#include <QPdfDocument>
#include <QPdfDocumentRenderOptions>
#include <QPdfLink>
#include <QPdfLinkModel>
#include <QUrl>
#include <QtDebug>

PdfPages::PdfPages() = default;
PdfPages::~PdfPages() { qDeleteAll(m_docs); }

QPdfDocument *PdfPages::doc(const QString &file) {
    if (QPdfDocument *d = m_docs.value(file)) return d;
    auto *d = new QPdfDocument;
    if (d->load(file) != QPdfDocument::Error::None) {
        qWarning() << "cannot open PDF" << file << int(d->error());
    }
    if (m_docs.size() > 4) {  // keep a few documents open
        qDeleteAll(m_docs);
        m_docs.clear();
    }
    m_docs.insert(file, d);
    return d;
}

int PdfPages::pageCount(const QString &file) { return doc(file)->pageCount(); }

QSizeF PdfPages::pageSize(const QString &file, int page) { return doc(file)->pagePointSize(page); }

PdfPages::Link PdfPages::linkAt(const QString &file, int page, QPointF at) {
    QPdfDocument *d = doc(file);
    if (page < 0 || page >= d->pageCount()) return {};
    QPdfLinkModel m;
    m.setDocument(d);
    m.setPage(page);
    // a finger is not exact: the point itself first, then around it
    for (const QPointF &o : {QPointF(0, 0), QPointF(0, -5), QPointF(0, 5), QPointF(-5, 0), QPointF(5, 0)}) {
        const QPdfLink l = m.linkAt(at + o);
        if (l.url().isValid() && !l.url().isEmpty()) return {-1, l.url().toString()};
        if (l.isValid() && l.page() >= 0) return {l.page(), QString()};
    }
    return {};
}

QImage PdfPages::render(const QString &file, int page, QSize scaledSize, QRect clip) {
    QPdfDocument *d = doc(file);
    if (page < 0 || page >= d->pageCount() || clip.isEmpty()) return QImage();
    QPdfDocumentRenderOptions opt;
    opt.setScaledSize(scaledSize);
    opt.setScaledClipRect(clip);
    QImage img = d->render(page, clip.size(), opt);
    if (img.isNull()) return img;
    // transparent areas are paper
    QImage out(img.size(), QImage::Format_Grayscale8);
    out.fill(Qt::white);
    {
        QImage argb = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < argb.height(); y++) {
            const QRgb *src = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
            uchar *dst = out.scanLine(y);
            for (int x = 0; x < argb.width(); x++) {
                QRgb c = src[x];
                int a = qAlpha(c);
                int g = (qRed(c) * 11 + qGreen(c) * 16 + qBlue(c) * 5) / 32;  // premultiplied grey
                dst[x] = (uchar)std::min(255, g + (255 - a));
            }
        }
    }
    return out;
}

void multiplyInto(uchar *ink, int inkStride, const QImage &bg, int w, int h) {
    for (int y = 0; y < h && y < bg.height(); y++) {
        uchar *row = ink + (size_t)y * inkStride;
        const uchar *b = bg.constScanLine(y);
        for (int x = 0; x < w && x < bg.width(); x++) row[x] = (uchar)((row[x] * b[x] + 127) / 255);
    }
}
