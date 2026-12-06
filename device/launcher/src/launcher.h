// Launcher model: configuration, app list, KOReader "continue reading" and app start.
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>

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

    Q_INVOKABLE void reload();               // config and app list
    Q_INVOKABLE void refreshReading();       // KOReader last book
    Q_INVOKABLE void launch(const QString &id);
    Q_INVOKABLE void openLastBook();

signals:
    void changed();
    void readingChanged();
    void statusChanged();

private:
    QVariantMap appEntry(const QString &id) const;
    void discoverApps();
    void startApp(const QString &path, const QStringList &args, const QString &title);
    void setStatus(const QString &s);
    QString dev(const QString &p) const { return m_root + p; } // test root prefix

    QString m_configPath, m_root;
    QMap<QString, QVariantMap> m_apps;       // id -> {id,title,path,args,special}
    QVariantList m_dock, m_grid, m_allApps;
    int m_columns = 4;
    bool m_showReading = true;
    int m_calendarDays = 1;
    int m_bottomInset = -1;
    QVariantMap m_reading;
    QString m_status;
};
