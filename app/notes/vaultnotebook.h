// A FineNotes notebook of an Obsidian vault, open in InkPad Notes.
//
// The InkPad is one more FineNotes device: it reads every device's page files
// and writes only its own (`<page>.<device>.md`, `_meta.<device>.md`), so it
// cannot damage what another device wrote. Whatever the app cannot edit
// (pictures, text boxes, tables...) is drawn under the ink and left alone.
#pragma once
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QMap>
#include <QObject>
#include <QPointF>
#include <QSet>
#include <QString>
#include <atomic>
#include <map>
#include <set>
#include <unordered_map>

#include "fnengine.h"
#include "inkcore/model.h"
#include "pdfpages.h"

// The vault folder: finding notes and pictures the way Obsidian does.
class Vault {
public:
    explicit Vault(const QString &root) : m_root(root) {}
    QString root() const { return m_root; }
    // The file a link means: a path from the vault's root, one beside the note, or just a name.
    QString resolve(const QString &link, const QString &fromFile = QString(), const QStringList &suffixes = {QString()}) const;
    void forget() { m_byName.clear(); }  // files were added or removed
    static bool isNotebook(const QString &file);  // a FineNotes notebook (by name or frontmatter)
    static QString titleOf(const QString &file);  // the name without .notebook.md or .md

private:
    QString m_root;
    mutable QHash<QString, QString> m_byName;  // lower-case file name -> path
};

class VaultNotebook : public QObject {
    Q_OBJECT
public:
    // FineNotes pages are 1024 px wide where inkcore's are 1404 units.
    static constexpr float kScale = 1404.0f / 1024.0f;

    VaultNotebook(FnEngine *engine, const Vault *vault, PdfPages *pdf, const QString &device, const QString &file, QObject *parent = nullptr);
    ~VaultNotebook() override;

    bool open(inkcore::Notebook &out, QString *error);
    // Writes what changed. The work is done on the engine's thread; `saved` follows.
    void save(const inkcore::Notebook &nb, const std::set<std::string> &changed);
    void finish() { m_engine->drain(); }  // waits for every save
    bool saveFailed() const { return m_failed; }
    // Whether another device's files changed since they were read.
    bool changedOnDisk() const;
    bool reload(inkcore::Notebook &out, QString *error);  // `pageId` answers for the new ids
    std::string pageId(const std::string &old) const;     // the id a page has after a reload

    QString file() const { return m_file; }
    QString why() const { return m_why; }                 // why nothing can be edited ("" when it can)
    int pending() const { return m_pending; }             // files still to come from other devices
    bool single() const { return m_single; }
    bool canEdit(const inkcore::Page &p) const { return m_why.isEmpty() && !m_readOnly.count(p.id); }

    // Paper and the elements that are only shown, multiplied into `ink`.
    void paint(const inkcore::Page &p, float scale, QRect clip, uchar *ink, int stride);
    QString paintKey(const inkcore::Page &p) const { return QString::fromStdString(p.paper) + QString::number(m_revision); }
    QString paperName(const inkcore::Page &p) { return paperOf(p).name; }
    QString paperKind(const inkcore::Page &p) { return paperOf(p).kind; }    // FineNotes' word for its template
    double paperSpacing(const inkcore::Page &p) { return paperOf(p).factor; }  // 1: the template's own spacing
    // What a tap at `at` (page units) leads to: a link's target as FineNotes
    // writes it ("Note#Heading", "#page=3", "https://..."), or "".
    QString linkAt(const inkcore::Notebook &nb, size_t page, QPointF at);
    int pageOf(const QString &subpath);  // the page "#page=3" or "#Page 3" names, from 0, or -1

    // The same page with another template, and a new page after page `at`.
    std::string withTemplate(const inkcore::Page &p, const QString &kind, double factor);
    inkcore::Page pageAfter(const inkcore::Notebook &nb, size_t at);

    // Ink as it is stored in a FineNotes notebook: other tools' look is mapped to pens it knows.
    static void adapt(inkcore::Stroke &s);

    static QString deviceId(FnEngine *engine, const QString &settingsDir);
    static bool writeFile(const QString &path, const QByteArray &data);

signals:
    void saved(bool ok);

private:
    struct Paper { QJsonArray ops; QString name, kind; double factor = 1; bool dark = false; };
    const Paper &paperOf(const inkcore::Page &p);
    QJsonObject readFiles();
    QMap<QString, QString> stamps() const;
    bool take(const QJsonObject &answer, inkcore::Notebook &out, QString *error);
    void drawOps(QPainter &g, const QJsonArray &ops, float scale, QSize page, QRect clip);

    FnEngine *m_engine;
    const Vault *m_vault;
    PdfPages *m_pdf;
    QString m_device, m_file, m_pages, m_why;
    int m_session = 0, m_pending = 0, m_revision = 0;
    bool m_single = false;
    std::atomic<bool> m_failed{false};  // set on the engine thread
    std::set<std::string> m_readOnly;
    QMap<QString, QString> m_stamps;
    // which stroke of FineNotes each stroke object on a page is; the pointer
    // is held so that its address is not used again
    struct Known { inkcore::StrokePtr stroke; int handle; };
    std::map<std::string, std::unordered_map<const inkcore::Stroke *, Known>> m_known;
    int m_nextHandle = 1;
    std::map<std::string, QJsonArray> m_elements;  // shown only, by page id
    struct InkLink { QRectF box; QString target; };
    std::map<std::string, QVector<InkLink>> m_links;  // linked ink, by page id
    static QVector<InkLink> linksOf(const QJsonArray &a);
    QHash<QString, Paper> m_papers;
    QHash<QString, QImage> m_images;
    std::map<std::string, std::string> m_ids;      // app page id -> FineNotes page id (engine thread, read after finish())
};
