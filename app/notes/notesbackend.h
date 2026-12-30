// Notebook library and editing state, exposed to QML.
#pragma once
#include <QMap>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <memory>
#include <vector>

#include "inkcore/editor.h"
#include "pdfpages.h"
#include <QImage>
#include "inkcore/model.h"
#include "vaultnotebook.h"
#include <QTimer>

class NotesBackend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList notebooks READ notebooks NOTIFY notebooksChanged)
    Q_PROPERTY(bool isOpen READ isOpen NOTIFY documentChanged)
    Q_PROPERTY(QString title READ title NOTIFY documentChanged)
    Q_PROPERTY(int pageIndex READ pageIndex NOTIFY pageChanged)
    Q_PROPERTY(int pageCount READ pageCount NOTIFY pageChanged)
    Q_PROPERTY(QString templateName READ templateName NOTIFY pageChanged)
    Q_PROPERTY(int templateSpacing READ templateSpacing NOTIFY pageChanged)  // 0 small, 1 medium, 2 large
    Q_PROPERTY(QString tool READ tool WRITE setTool NOTIFY toolChanged)
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY toolChanged)
    Q_PROPERTY(int sizeIndex READ sizeIndex WRITE setSizeIndex NOTIFY toolChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectionChanged)
    Q_PROPERTY(bool hasClipboard READ hasClipboard NOTIFY selectionChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString rootDir READ rootDir CONSTANT)
    Q_PROPERTY(int thumbRev READ thumbRev NOTIFY thumbsChanged)
    Q_PROPERTY(QVariantList links READ links NOTIFY pageChanged)
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY pageChanged)
    // Obsidian vault: FineNotes notebooks are opened like our own, ordinary notes only shown
    Q_PROPERTY(bool inVault READ inVault NOTIFY notebooksChanged)          // the library shows the vault
    Q_PROPERTY(bool vaultNotebook READ isVaultNotebook NOTIFY documentChanged)
    Q_PROPERTY(bool canEdit READ canEdit NOTIFY pageChanged)
    Q_PROPERTY(bool canEditPages READ canEditPages NOTIFY pageChanged)
    Q_PROPERTY(QString readOnlyReason READ readOnlyReason NOTIFY pageChanged)
    Q_PROPERTY(QVariantList vaultTemplates READ vaultTemplates NOTIFY documentChanged)
    Q_PROPERTY(QString docPath READ docPath NOTIFY docChanged)            // note being shown, "" = none
    Q_PROPERTY(QString docTitle READ docTitle NOTIFY docChanged)
    Q_PROPERTY(QString currentFolder READ currentFolder NOTIFY notebooksChanged)  // relative to rootDir, "" = top

public:
    explicit NotesBackend(QObject *parent = nullptr);
    ~NotesBackend() override;

    QVariantList notebooks() const { return m_list; }
    bool isOpen() const { return m_nb != nullptr; }
    QString title() const;
    int pageIndex() const { return (int)m_page; }
    int pageCount() const;
    QString templateName() const;
    int templateSpacing() const;
    QString tool() const { return m_tool; }
    QString mode() const { return m_mode; }
    // eraser used by the pen side button: the one last picked in the toolbar
    QString lastEraser() const { return m_lastEraser; }
    int sizeIndex() const { return m_size; }
    bool canUndo() const { return m_ed && m_ed->can_undo(); }
    bool canRedo() const { return m_ed && m_ed->can_redo(); }
    bool hasSelection() const { return !m_sel.empty(); }
    bool hasClipboard() const { return !m_clip.empty(); }
    QString status() const { return m_status; }
    QString rootDir() const { return m_root; }
    QString currentFolder() const { return m_dir; }
    int thumbRev() const { return m_thumbRev; }
    QVariantList links() const;

    bool inVault() const { return m_inVault; }
    bool isVaultNotebook() const { return m_vn != nullptr; }
    bool canEdit() const { return m_nb && (!m_vn || m_vn->canEdit(m_nb->pages[m_page])); }
    bool canEditPages() const { return m_nb && (!m_vn || (m_vn->why().isEmpty() && !m_vn->single())); }
    QString readOnlyReason() const;
    QVariantList vaultTemplates();
    QString docPath() const { return m_docs.isEmpty() ? QString() : m_docs.last(); }
    QString docTitle() const { return m_docs.isEmpty() ? QString() : Vault::titleOf(m_docs.last()); }
    QString vaultRoot() const { return m_vault.root(); }
    const Vault &vault() const { return m_vault; }
    Q_INVOKABLE void openVault();
    Q_INVOKABLE void fetchChanges() { reloadVault(true); }  // refresh button
    Q_INVOKABLE void openDocument(const QString &path);
    Q_INVOKABLE void followLink(const QString &target);  // from the note or notebook being shown
    bool followLinkAt(QPointF at);         // a tap on the open page (page units); false: no link there
    Q_INVOKABLE void goBack();             // to where the last link was followed
    bool canGoBack() const { return !m_back.isEmpty(); }
    Q_INVOKABLE void closeDocument();                    // back to the note before it, or the library

    void setTool(const QString &t);
    void setMode(const QString &m);
    void setSizeIndex(int s);

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void createNotebook(const QString &title);
    Q_INVOKABLE void openNotebook(const QString &folder);
    Q_INVOKABLE void openSoon(const QString &folder);  // says so first: a large notebook takes seconds
    Q_INVOKABLE void closeNotebook();
    Q_INVOKABLE void goHome();             // house button: save, remember the open notebook, quit
    QString lastNotebook() const;          // notebook open when the house button was used
    Q_INVOKABLE void deleteNotebook(const QString &folder);
    Q_INVOKABLE void openFolder(const QString &path);
    Q_INVOKABLE void upFolder();
    Q_INVOKABLE void createFolder(const QString &name);
    Q_INVOKABLE void renameItem(const QString &path, const QString &name);
    Q_INVOKABLE bool deleteFolder(const QString &path);   // empty folders only
    Q_INVOKABLE QVariantList allFolders() const;
    Q_INVOKABLE void moveItem(const QString &path, const QString &targetDir);
    Q_INVOKABLE QString exportPdf();
    Q_INVOKABLE QString exportPdfOf(const QString &folder);
    Q_INVOKABLE void nextPage();
    Q_INVOKABLE void prevPage();
    Q_INVOKABLE void addPage();
    Q_INVOKABLE void deletePage();
    Q_INVOKABLE void cycleTemplate();
    Q_INVOKABLE void setTemplate(const QString &name, int spacingIndex);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void deleteSelection();
    Q_INVOKABLE void copySelection();
    Q_INVOKABLE void cutSelection();
    // page overview
    Q_INVOKABLE void goToPage(int i);
    Q_INVOKABLE void movePage(int from, int to);
    Q_INVOKABLE void duplicatePageAt(int i);
    Q_INVOKABLE void deletePageAt(int i);
    Q_INVOKABLE void insertPageAfter(int i);
    // PDF import
    Q_INVOKABLE QVariantList pdfFiles() const;
    Q_INVOKABLE void importPdf(const QString &path);
    // planner links (on the current lasso selection)
    Q_INVOKABLE QVariantList plannerTasks() const;
    Q_INVOKABLE void addLink(const QString &kind, const QString &target, const QString &label);
    Q_INVOKABLE void removeLink(int index);
    Q_INVOKABLE void openLink(int index);
    Q_INVOKABLE void paste();
    Q_INVOKABLE void scaleSelection(double f);
    void transformSelection(const inkcore::Affine &m);
    Q_INVOKABLE void rotateSelection(double degrees);
    Q_INVOKABLE void clearSelection();

    // used by PageCanvas
    inkcore::Page *page();
    QImage renderPageImage(int index, int width);  // thumbnails, PDF export
    // multiply the page's PDF background (if any) into ink rendered at `scale`;
    // clip is in scaled-page pixels, ink has the clip's size
    void applyBackground(const inkcore::Page &p, float scale, QRect clip, uchar *ink, int stride, const QString &folder = QString());
    QString backgroundFile(const inkcore::Page &p, const QString &folder = QString()) const;
    bool hasBackground(const inkcore::Page &p) const { return m_vn || !backgroundFile(p).isEmpty(); }
    QString backgroundKey(const inkcore::Page &p) const { return m_vn ? m_vn->paintKey(p) : QString(); }
    // a stroke about to be written into the open notebook
    void prepareStroke(inkcore::Stroke &s) const { if (m_vn) VaultNotebook::adapt(s); }
    void setInUse(bool inUse);  // no looking for changes while nobody reads
    bool penBusy = false;  // set by the page view: ink not handed over yet
    QImage renderPage(const inkcore::Page &p, const QString &folder, int width);
    inkcore::Editor *editor() { return m_ed.get(); }
    size_t layer() const { return 0; }
    inkcore::Tool toolEnum() const;
    float strokeWidth() const;
    const inkcore::Selection &selection() const { return m_sel; }
    void setSelection(const inkcore::Selection &s);
    // after any edit: save and notify; full=false when the canvas already shows the change
    void edited(bool full = true);

signals:
    void vaultWritten();
    void docChanged();
    void notebooksChanged();
    void documentChanged();
    void pageChanged();      // different page or page content replaced (undo, delete)
    void contentChanged();   // strokes on the current page changed
    void toolChanged();
    void historyChanged();
    void selectionChanged();
    void statusChanged();
    void thumbsChanged();

private:
    void setStatus(const QString &s);
    void save();
    FnEngine *fineNotes();
    void openVaultNotebook(const QString &file);
    void saveVault();
    void reloadVault(bool asked = false);
    QString libraryRoot() const { return m_inVault ? m_vault.root() : m_root; }
    void refreshVault();
    QString folderFor(const QString &title) const;
    QString currentDir() const;
    static bool isNotebookDir(const QString &path);

    QString m_root;
    QString m_dir;  // current library folder, relative to m_root
    QVariantList m_list;
    QString m_folder;
    std::unique_ptr<inkcore::Notebook> m_nb;
    std::unique_ptr<inkcore::Editor> m_ed;
    size_t m_page = 0;
    QString m_tool = QStringLiteral("ballpoint");
    QString m_mode = QStringLiteral("draw");
    QString m_lastEraser = QStringLiteral("eraseArea");
    int m_size = 1;
    QMap<QString, int> m_sizes;          // size per tool
    QString m_newTemplate = QStringLiteral("lined");
    int m_newSpacing = 1;
    QString settingsFile() const;
    void loadSettings();
    void saveSettings() const;
    inkcore::Selection m_sel;
    std::vector<inkcore::StrokePtr> m_clip;
    std::string m_clipPageId;
    int m_thumbRev = 0;
    PdfPages m_pdf;
    Vault m_vault;
    bool m_inVault = false;
    std::unique_ptr<FnEngine> m_fn;           // made when a vault notebook is first opened
    std::unique_ptr<VaultNotebook> m_vn;      // set while the open notebook is one of the vault
    int m_saving = 0;                         // vault saves on their way
    bool m_resave = false;                    // the last one failed: write every page again
    QTimer m_poll;                            // looks for changes from other devices
    QString m_clipFrom;                       // notebook the clipboard's strokes came from
    QString m_vaultKind = QStringLiteral("ruled-wide");
    int m_vaultSpacing = 1;
    QStringList m_docs;
    struct Place { QString file; int page; qsizetype docs; };  // docs: how many notes were open below it
    QVector<Place> m_back;
    void openPlace(const QString &file, int page);
    bool m_opening = false;
    qint64 m_openMs = 0;                      // how long the vault notebook took to read
    QString m_status;
};
