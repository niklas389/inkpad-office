#include "markdownview.h"

#include <QAbstractTextDocumentLayout>
#include <QFile>
#include <QImageReader>
#include <QPainter>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextList>
#include <QTextTable>
#include <functional>
#include <QUrl>
#include <algorithm>

// Pictures come from the vault only; nothing is fetched from the web.
class VaultDocument : public QTextDocument {
public:
    VaultDocument(const Vault &vault, const QString &note, int width) : m_vault(vault), m_note(note), m_width(width) {}

protected:
    QVariant loadResource(int type, const QUrl &url) override {
        if (type != QTextDocument::ImageResource) return {};
        QString link = QUrl::fromPercentEncoding(url.toString().toUtf8());
        int want = 0;
        if (link.startsWith(QLatin1String("vault:"))) {
            link.remove(0, 6);
            const QString size = link.section('|', 1).section('|', -1).section('x', 0, 0);
            want = size.toInt() * 2;  // Obsidian's sizes are for a screen of about half our density
            link = link.section('|', 0, 0).section('#', 0, 0);
        }
        QImageReader in(m_vault.resolve(link, m_note));
        in.setAutoTransform(true);
        QSize s = in.size();
        if (s.isValid()) {
            const int w = std::min(m_width, want > 0 ? want : std::min(m_width, s.width() * 2));
            in.setScaledSize(QSize(w, std::max(1, (int)((qint64)w * s.height() / s.width()))));
        }
        const QImage img = in.read();
        return img.isNull() ? QVariant() : QVariant(img);
    }

private:
    const Vault &m_vault;
    QString m_note;
    int m_width;
};

static const QChar kMarkOn(0xE000), kMarkOff(0xE001);  // ==highlight==, set as a format afterwards

static QString link(const QString &inner) {
    const QString target = inner.section('|', 0, 0).trimmed();
    QString label = inner.contains('|') ? inner.section('|', 1).trimmed() : target;
    if (label.startsWith('#')) label.remove(0, 1);
    label.replace('[', QLatin1String("\\[")).replace(']', QLatin1String("\\]"));
    return QStringLiteral("[%1](vault:%2)").arg(label, QString::fromLatin1(QUrl::toPercentEncoding(target)));
}

static QString inlines(QString line) {
    static const QRegularExpression embed(QStringLiteral("!\\[\\[([^\\]]+)\\]\\]")), wiki(QStringLiteral("\\[\\[([^\\]]+)\\]\\]")),
        mark(QStringLiteral("==(?=\\S)(.+?)==")), picture(QStringLiteral("\\.(png|jpe?g|gif|bmp|svg|webp)$"), QRegularExpression::CaseInsensitiveOption);
    // text between `backticks` stays as it is
    QStringList parts = line.split('`');
    for (int i = 0; i < parts.size(); i += 2) {
        QString &p = parts[i];
        const auto each = [&p](const QRegularExpression &re, const std::function<QString(const QString &)> &f) {
            QString out;
            qsizetype at = 0;
            for (auto it = re.globalMatch(p); it.hasNext();) {
                const auto m = it.next();
                out += p.mid(at, m.capturedStart() - at) + f(m.captured(1));
                at = m.capturedEnd();
            }
            p = out + p.mid(at);
        };
        each(embed, [](const QString &x) {
            if (picture.match(x.section('|', 0, 0)).hasMatch())
                return QStringLiteral("![picture](vault:%1)")  /* Qt drops one without a name */.arg(QString::fromLatin1(QUrl::toPercentEncoding(x)));
            return QStringLiteral("→ ") + link(x);
        });
        each(wiki, link);
        each(mark, [](const QString &x) { return kMarkOn + x + kMarkOff; });
    }
    return parts.join('`');
}

QString MarkdownView::toQt(const QString &text) {
    QString t = text;
    t.remove('\r');
    static const QRegularExpression front(QStringLiteral("^---\\n[\\s\\S]*?\\n---[ \\t]*(\\n|$)")),
        callout(QStringLiteral("^((?:>\\s*)+)\\[!([\\w-]+)[^\\]]*\\][+-]?\\s*(.*)$")), fence(QStringLiteral("^\\s*(?:>\\s*)*(```+|~~~+)")),
        blockId(QStringLiteral("\\s\\^[A-Za-z0-9-]+$")), special(QStringLiteral("^\\s*(?:>\\s*)*(?:\\||#{1,6}\\s|---+\\s*$)"));
    t.remove(front);
    QStringList out;
    QString open;         // the fence of the code block we are in
    bool comment = false;  // in %%...%%
    const QStringList lines = t.split('\n');
    for (qsizetype i = 0; i < lines.size(); i++) {
        QString l = lines[i];
        const auto f = fence.match(l);
        if (!comment && f.hasMatch()) {
            if (open.isEmpty()) open = f.captured(1);
            else if (f.captured(1).startsWith(open)) open.clear();
            out << l;
            continue;
        }
        if (!open.isEmpty()) {
            out << l;
            continue;
        }
        QString kept;
        qsizetype at = 0;
        const bool had = comment || l.contains(QLatin1String("%%"));
        while (true) {
            const qsizetype p = l.indexOf(QLatin1String("%%"), at);
            if (!comment) kept += l.mid(at, p < 0 ? -1 : p - at);
            if (p < 0) break;
            comment = !comment;
            at = p + 2;
        }
        if (had && kept.trimmed().isEmpty()) continue;
        l = kept;
        const auto c = callout.match(l);
        if (c.hasMatch()) {
            QString title = c.captured(3).trimmed();
            if (title.isEmpty()) title = c.captured(2).left(1).toUpper() + c.captured(2).mid(1);
            out << c.captured(1) + QStringLiteral("**") + inlines(title) + QStringLiteral("**") << c.captured(1);
            continue;
        }
        l.remove(blockId);
        l = inlines(l);
        // Obsidian shows a single line break as one
        if (!l.trimmed().isEmpty() && !special.match(l).hasMatch() && i + 1 < lines.size() && !lines[i + 1].trimmed().isEmpty()) l += QStringLiteral("  ");
        out << l;
    }
    return out.join('\n');
}

MarkdownView::MarkdownView(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setOpaquePainting(true);
    setFillColor(Qt::white);
}
MarkdownView::~MarkdownView() = default;

void MarkdownView::setBackend(NotesBackend *b) {
    if (m_backend == b) return;
    if (m_backend) disconnect(m_backend, nullptr, this, nullptr);
    m_backend = b;
    if (b) connect(b, &NotesBackend::docChanged, this, [this] {
        m_page = 0;
        load();
    });
    emit backendChanged();
    load();
}

void MarkdownView::geometryChange(const QRectF &n, const QRectF &o) {
    QQuickPaintedItem::geometryChange(n, o);
    if (n.size() != o.size()) load();
}

int MarkdownView::pages() const { return m_doc ? std::max(1, m_doc->pageCount()) : 1; }

void MarkdownView::setPage(int p) {
    p = std::clamp(p, 0, pages() - 1);
    if (p == m_page) return;
    m_page = p;
    emit pagesChanged();
    update();
}

void MarkdownView::setFontSize(int px) {
    px = std::clamp(px, 20, 56);
    if (px == m_px) return;
    const double at = (double)m_page / pages();  // stay near the same place
    m_px = px;
    load();
    setPage((int)(at * pages()));
    emit pagesChanged();
}

void MarkdownView::load() {
    const QString path = m_backend ? m_backend->docPath() : QString();
    m_path = path;
    if (path.isEmpty() || width() < 50 || height() < 50) {
        m_doc.reset();
        update();
        return;
    }
    QFile f(path);
    const QString text = f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QStringLiteral("*This note cannot be read.*");
    const int margin = 48;
    m_doc = std::make_unique<VaultDocument>(m_backend->vault(), path, (int)width() - 2 * margin);
    QFont font;
    font.setPixelSize(m_px);
    m_doc->setDefaultFont(font);
    m_doc->setDocumentMargin(margin);
    m_doc->setPageSize(QSizeF(width(), height()));
    m_doc->setMarkdown(toQt(text), QTextDocument::MarkdownDialectGitHub);
    m_doc->setPageSize(QSizeF(width(), height()));

    QTextCursor c(m_doc.get());
    // ==highlight==: grey behind the text
    for (;;) {
        const QTextCursor a = m_doc->find(QString(kMarkOn), 0);
        if (a.isNull()) break;
        const QTextCursor b = m_doc->find(QString(kMarkOff), a);
        const int from = a.selectionStart(), to = b.isNull() ? from + 1 : b.selectionStart();
        c.setPosition(from + 1);
        c.setPosition(to, QTextCursor::KeepAnchor);
        QTextCharFormat grey;
        grey.setBackground(QColor(212, 212, 212));
        c.mergeCharFormat(grey);
        if (!b.isNull()) {
            c.setPosition(to);
            c.deleteChar();
        }
        c.setPosition(from);
        c.deleteChar();
    }
    // e-ink: links black and underlined, readable tables and headings
    for (QTextBlock bl = m_doc->begin(); bl.isValid(); bl = bl.next()) {
        for (auto it = bl.begin(); !it.atEnd(); ++it) {
            const QTextFragment fr = it.fragment();
            if (!fr.charFormat().isAnchor()) continue;
            c.setPosition(fr.position());
            c.setPosition(fr.position() + fr.length(), QTextCursor::KeepAnchor);
            QTextCharFormat cf;
            cf.setForeground(Qt::black);
            cf.setFontUnderline(true);
            c.mergeCharFormat(cf);
        }
        // air between paragraphs (Qt sets none for most), code in one width
        const QTextBlockFormat had = bl.blockFormat();
        QTextBlockFormat bf;
        c.setPosition(bl.position());
        c.setPosition(bl.position() + bl.length() - 1, QTextCursor::KeepAnchor);
        const bool code = had.hasProperty(QTextFormat::BlockCodeFence) || had.hasProperty(QTextFormat::BlockCodeLanguage);
        if (code) {
            bf.setLeftMargin(m_px);
            bf.setBackground(QColor(238, 238, 238));
            QTextCharFormat mono;
            mono.setFontFamilies({QStringLiteral("Liberation Mono"), QStringLiteral("monospace")});
            c.mergeCharFormat(mono);
        } else if (!c.currentTable()) {
            bf.setTopMargin(had.headingLevel() ? m_px * 0.9 : 0);
            bf.setBottomMargin(m_px * (bl.textList() ? 0.2 : 0.5));
        }
        if (bf.propertyCount()) c.mergeBlockFormat(bf);
        if (QTextTable *t = QTextCursor(bl).currentTable()) {
            QTextTableFormat tf = t->format();
            if (tf.cellPadding() < 8) {
                tf.setBorder(1);
                tf.setBorderCollapse(true);
                tf.setBorderBrush(Qt::black);
                tf.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
                tf.setCellPadding(8);
                t->setFormat(tf);
            }
        }
    }
    m_page = std::clamp(m_page, 0, pages() - 1);
    emit pagesChanged();
    update();
}

QString MarkdownView::linkAt(double x, double y) const {
    if (!m_doc) return {};
    QString a = m_doc->documentLayout()->anchorAt(QPointF(x, y + m_page * height()));
    if (a.isEmpty() || a.contains(QLatin1String("://"))) return {};  // the web stays closed
    a = QUrl::fromPercentEncoding(a.toUtf8());
    if (a.startsWith(QLatin1String("vault:"))) a.remove(0, 6);
    return a;
}

void MarkdownView::paint(QPainter *p) {
    p->fillRect(QRectF(0, 0, width(), height()), Qt::white);
    if (!m_doc) return;
    p->setRenderHint(QPainter::Antialiasing, true);
    p->setRenderHint(QPainter::SmoothPixmapTransform, true);
    p->translate(0, -m_page * height());
    m_doc->drawContents(p, QRectF(0, m_page * height(), width(), height()));
}
