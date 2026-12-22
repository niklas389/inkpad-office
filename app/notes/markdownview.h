// An ordinary Obsidian note, shown page by page (view only).
#pragma once
#include <QQuickPaintedItem>
#include <memory>

#include "notesbackend.h"

class QTextDocument;

class MarkdownView : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(NotesBackend *backend READ backend WRITE setBackend NOTIFY backendChanged)
    Q_PROPERTY(int page READ page WRITE setPage NOTIFY pagesChanged)
    Q_PROPERTY(int pages READ pages NOTIFY pagesChanged)
    Q_PROPERTY(int fontSize READ fontSize WRITE setFontSize NOTIFY pagesChanged)
public:
    explicit MarkdownView(QQuickItem *parent = nullptr);
    ~MarkdownView() override;
    NotesBackend *backend() const { return m_backend; }
    void setBackend(NotesBackend *b);
    int page() const { return m_page; }
    void setPage(int p);
    int pages() const;
    int fontSize() const { return m_px; }
    void setFontSize(int px);
    // The link at a place of this item ("" for none), as followLink() takes it.
    Q_INVOKABLE QString linkAt(double x, double y) const;
    void paint(QPainter *p) override;

    // Obsidian's Markdown made into what Qt reads (public for tests)
    static QString toQt(const QString &text);

signals:
    void backendChanged();
    void pagesChanged();

protected:
    void geometryChange(const QRectF &n, const QRectF &o) override;

private:
    void load();
    NotesBackend *m_backend = nullptr;
    std::unique_ptr<QTextDocument> m_doc;
    QString m_path;
    int m_page = 0, m_px = 30;
};
