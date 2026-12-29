// Launcher model: configuration, app list, KOReader "continue reading" and app start.
#pragma once

#include <QHash>
#include <QImage>
#include <QJsonObject>
#include <QMutex>
#include <QDate>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

class Launcher : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList dock READ dock NOTIFY changed)
    Q_PROPERTY(QVariantList grid READ grid NOTIFY changed)
    Q_PROPERTY(QVariantList allApps READ allApps NOTIFY changed)
    Q_PROPERTY(int gridColumns READ gridColumns NOTIFY changed)
    Q_PROPERTY(QVariantMap continueReading READ continueReading NOTIFY readingChanged)
    Q_PROPERTY(bool showContinueReading READ showContinueReading NOTIFY changed)
    Q_PROPERTY(int calendarDays READ calendarDays NOTIFY changed)
    // "widgets" object of the config (e.g. weather_style: "list" | "columns")
    Q_PROPERTY(QVariantMap widgetOptions READ widgetOptions NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    // Home page grid (M2): columns x rows cells; items carry col,row,cols,rows and either
    // "widget" (continue_reading, calendar, tasks) or an app entry ("id","title").
    Q_PROPERTY(int homeColumns READ homeColumns NOTIFY changed)
    Q_PROPERTY(int homeRows READ homeRows NOTIFY changed)
    Q_PROPERTY(QVariantList homeItems READ homeItems NOTIFY changed)
    Q_PROPERTY(bool showDate READ showDate NOTIFY changed)
    Q_PROPERTY(QString bootApp READ bootApp NOTIFY changed)
    // [{name, apps: [entry]}]; the last one is "Other" (apps in no category).
    Q_PROPERTY(QVariantList categories READ categories NOTIFY changed)
    Q_PROPERTY(QStringList categoryNames READ categoryNames NOTIFY changed)
    Q_PROPERTY(QString iconDir READ iconDir CONSTANT)
    // All apps including hidden ones; each entry has "hidden".
    Q_PROPERTY(QVariantList allAppsWithHidden READ allAppsWithHidden NOTIFY changed)
    // M4: notebooks of InkPad Notes, most recently changed first:
    // {title, path, folder, modified (ms), pages, thumb (file URL or "")}.
    Q_PROPERTY(QVariantList notebooks READ notebooks NOTIFY notebooksChanged)
    // False while another app is in front; the widgets' clocks stop then.
    Q_PROPERTY(bool inFront READ inFront NOTIFY inFrontChanged)

public:
    explicit Launcher(QString configPath, QString root, QObject *parent = nullptr);

    QVariantList dock() const { return m_dock; }
    QVariantList grid() const { return m_grid; }
    QVariantList allApps() const { return m_allApps; }
    int gridColumns() const { return m_columns; }
    QVariantMap continueReading() const { return m_reading; }
    bool showContinueReading() const { return m_showReading; }
    int calendarDays() const { return m_calendarDays; }
    QVariantMap widgetOptions() const { return m_widgetOptions; }
    QString status() const { return m_status; }
    int bottomInset() const { return m_bottomInset; }   // -1 = automatic
    int homeColumns() const { return m_homeColumns; }
    int homeRows() const { return m_homeRows; }
    QVariantList homeItems() const { return m_homeItems; }
    bool showDate() const { return m_showDate; }
    QVariantList allAppsWithHidden() const { return m_allAppsWithHidden; }
    QString bootApp() const { return m_bootApp; }
    QVariantList notebooks() const { return m_notebooks; }
    QVariantList categories() const { return m_categories; }
    QStringList categoryNames() const;
    QString iconDir() const { return QStringLiteral("/mnt/ext1/system/inkpad-launcher/icons"); }
    // Icon image for the image provider ("normal" or "pressed"); null if none.
    QImage icon(const QString &id, bool pressed);        // app started at boot, empty = none

    bool inFront() const { return m_inFront; }
    void setInFront(bool on)
    {
        if (on != m_inFront) {
            m_inFront = on;
            emit inFrontChanged();
        }
    }

    Q_INVOKABLE void reload();               // config and app list
    Q_INVOKABLE void refreshReading();       // KOReader last book
    Q_INVOKABLE void launch(const QString &id);
    Q_INVOKABLE void openLastBook();
    // Planner on a view (day|week|month|tasks) and date; a running planner hands over to the new start.
    Q_INVOKABLE void openPlanner(const QString &view, const QDate &date);
    Q_INVOKABLE void openPlannerTask(const QString &taskId);   // task editor
    Q_INVOKABLE void openPlannerEvent(const QString &uid, const QDate &date);
    // InkPad Notes: open a notebook folder / create one (a running app is only brought to the front).
    Q_INVOKABLE void openNotebook(const QString &path);
    Q_INVOKABLE void newNotebook();
    Q_INVOKABLE void refreshNotebooks();
    // M4 on-device editing. items: [{widget | id, col, row, cols, rows}]; ids: dock apps in order.
    Q_INVOKABLE bool saveHome(int columns, int rows, const QVariantList &items);
    Q_INVOKABLE bool setDock(const QStringList &ids);
    // Weather widget place (name "" keeps the place) and units ("celsius" | "fahrenheit").
    Q_INVOKABLE bool setWeather(const QString &name, double latitude, double longitude, const QString &units);
    QString configPath() const { return m_configPath; }
    Q_INVOKABLE bool setHidden(const QString &id, bool hidden);   // writes the config file
    Q_INVOKABLE bool setBootApp(const QString &id);               // "" = none
    Q_INVOKABLE bool setCalendarDays(int days);                   // 1, 2 or 7
    Q_INVOKABLE bool setWidgetOption(const QString &key, const QVariant &value);
    Q_INVOKABLE QStringList iconFiles() const;
    Q_INVOKABLE QString iconUrl(const QString &file) const;      // file:// URL for a picker thumbnail                    // PNGs in iconDir (no pressed variants)
    Q_INVOKABLE bool setIcon(const QString &id, const QString &file);   // "" = back to default
    Q_INVOKABLE bool setCategory(const QString &id, const QString &category);  // "" = none
    Q_INVOKABLE bool isRunning(const QString &id) const;   // app has a task
    Q_INVOKABLE void notify(const QString &s) { setStatus(s); }
    QString title(const QString &id) const { return m_apps.value(id).value("title").toString(); }
    Q_INVOKABLE void requestRestart() { emit restartRequested(); }

signals:
    void changed();
    void readingChanged();
    void statusChanged();
    void restartRequested();
    void notebooksChanged();
    void inFrontChanged();

private:
    QVariantMap appEntry(const QString &id) const;
    void discoverApps();
    void startApp(const QString &path, const QStringList &args, const QString &title);
    void startWithArgs(const QString &id, const QStringList &args, bool takeover = false);
    void setStatus(const QString &s);
    bool editConfig(const std::function<void(QJsonObject &)> &change);
    QString dev(const QString &p) const { return m_root + p; } // test root prefix

    QString m_configPath, m_root;
    QMap<QString, QVariantMap> m_apps;       // id -> {id,title,path,args,special}
    QVariantList m_dock, m_grid, m_allApps;
    int m_columns = 4;
    bool m_showReading = true;
    bool m_inFront = true;
    int m_calendarDays = 1;
    QVariantMap m_widgetOptions;
    int m_bottomInset = -1;
    QVariantMap decorate(QVariantMap e) const;   // adds icon fields
    QImage themeIcon(const QString &name);
    QHash<QString, QPair<QString, QString>> m_iconFiles;   // id -> normal, pressed (config)
    QHash<QString, QImage> m_themeCache;
    QMutex m_iconMutex;
    QVariantList m_categories;
    int m_iconRev = 0;
    int m_homeColumns = 4, m_homeRows = 6;
    QVariantList m_homeItems, m_allAppsWithHidden;
    bool m_showDate = false;
    QString m_bootApp;
    QVariantMap m_reading;
    QVariantList m_notebooks;
    QString m_status;
    class QTimer *m_statusTimer = nullptr;
};
