// Launcher model: configuration, app list, KOReader "continue reading" and app start.
#pragma once

#include <QJsonObject>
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
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    // Home page grid (M2): columns x rows cells; items carry col,row,cols,rows and either
    // "widget" (continue_reading, calendar, tasks) or an app entry ("id","title").
    Q_PROPERTY(int homeColumns READ homeColumns NOTIFY changed)
    Q_PROPERTY(int homeRows READ homeRows NOTIFY changed)
    Q_PROPERTY(QVariantList homeItems READ homeItems NOTIFY changed)
    Q_PROPERTY(bool showDate READ showDate NOTIFY changed)
    Q_PROPERTY(QString bootApp READ bootApp NOTIFY changed)
    // All apps including hidden ones; each entry has "hidden".
    Q_PROPERTY(QVariantList allAppsWithHidden READ allAppsWithHidden NOTIFY changed)

public:
    explicit Launcher(QString configPath, QString root, QObject *parent = nullptr);

    QVariantList dock() const { return m_dock; }
    QVariantList grid() const { return m_grid; }
    QVariantList allApps() const { return m_allApps; }
    int gridColumns() const { return m_columns; }
    QVariantMap continueReading() const { return m_reading; }
    bool showContinueReading() const { return m_showReading; }
    int calendarDays() const { return m_calendarDays; }
    QString status() const { return m_status; }
    int bottomInset() const { return m_bottomInset; }   // -1 = automatic
    int homeColumns() const { return m_homeColumns; }
    int homeRows() const { return m_homeRows; }
    QVariantList homeItems() const { return m_homeItems; }
    bool showDate() const { return m_showDate; }
    QVariantList allAppsWithHidden() const { return m_allAppsWithHidden; }
    QString bootApp() const { return m_bootApp; }        // app started at boot, empty = none

    Q_INVOKABLE void reload();               // config and app list
    Q_INVOKABLE void refreshReading();       // KOReader last book
    Q_INVOKABLE void launch(const QString &id);
    Q_INVOKABLE void openLastBook();
    Q_INVOKABLE bool setHidden(const QString &id, bool hidden);   // writes the config file
    Q_INVOKABLE bool setBootApp(const QString &id);               // "" = none
    Q_INVOKABLE bool isRunning(const QString &id) const;   // app has a task
    Q_INVOKABLE void notify(const QString &s) { setStatus(s); }
    QString title(const QString &id) const { return m_apps.value(id).value("title").toString(); }
    Q_INVOKABLE void requestRestart() { emit restartRequested(); }

signals:
    void changed();
    void readingChanged();
    void statusChanged();
    void restartRequested();

private:
    QVariantMap appEntry(const QString &id) const;
    void discoverApps();
    void startApp(const QString &path, const QStringList &args, const QString &title);
    void setStatus(const QString &s);
    bool editConfig(const std::function<void(QJsonObject &)> &change);
    QString dev(const QString &p) const { return m_root + p; } // test root prefix

    QString m_configPath, m_root;
    QMap<QString, QVariantMap> m_apps;       // id -> {id,title,path,args,special}
    QVariantList m_dock, m_grid, m_allApps;
    int m_columns = 4;
    bool m_showReading = true;
    int m_calendarDays = 1;
    int m_bottomInset = -1;
    int m_homeColumns = 4, m_homeRows = 6;
    QVariantList m_homeItems, m_allAppsWithHidden;
    bool m_showDate = false;
    QString m_bootApp;
    QVariantMap m_reading;
    QString m_status;
};
