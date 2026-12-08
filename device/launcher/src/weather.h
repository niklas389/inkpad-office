// Weather widget data (M5): Open-Meteo forecast for one place, set on the device.
// Config (inkpad-launcher.json): "weather": {"name", "latitude", "longitude", "units"}
// with units "celsius" or "fahrenheit". The last forecast is cached for offline starts.
#pragma once

#include <QDateTime>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

class Weather : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool configured READ configured NOTIFY changed)
    Q_PROPERTY(QString place READ place NOTIFY changed)
    Q_PROPERTY(QString units READ units NOTIFY changed)
    // {temperature, code, isDay, wind, text, icon}; empty without data
    Q_PROPERTY(QVariantMap current READ current NOTIFY changed)
    Q_PROPERTY(QVariantList hourly READ hourly NOTIFY changed)   // [{time, temperature, code, icon}]
    Q_PROPERTY(QVariantList daily READ daily NOTIFY changed)     // [{date, max, min, code, icon, text}]
    // Air quality (M6.1): {europeanAqi, usAqi, pm2_5, pm10, no2, o3, so2, co, label}; hourly [{time, aqi}]
    Q_PROPERTY(QVariantMap air READ air NOTIFY changed)
    Q_PROPERTY(QVariantList airHourly READ airHourly NOTIFY changed)
    Q_PROPERTY(QDateTime updated READ updated NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)          // last problem, empty if fine
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QVariantList searchResults READ searchResults NOTIFY searchChanged)  // [{name, detail, latitude, longitude}]
    Q_PROPERTY(bool searching READ searching NOTIFY searchChanged)
    Q_PROPERTY(QString searchError READ searchError NOTIFY searchChanged)

public:
    // configFile: the launcher config (read for "weather"); cacheFile: last forecast.
    Weather(QString configFile, QString cacheFile, QObject *parent = nullptr);

    bool configured() const { return m_lat.isValid(); }
    QString place() const { return m_place; }
    QString units() const { return m_units; }
    QVariantMap current() const { return m_current; }
    QVariantList hourly() const { return m_hourly; }
    QVariantMap air() const { return m_air; }
    QVariantList airHourly() const { return m_airHourly; }
    QVariantList daily() const { return m_daily; }
    QDateTime updated() const { return m_updated; }
    QString error() const { return m_error; }
    bool busy() const { return m_busy; }
    QVariantList searchResults() const { return m_results; }
    bool searching() const { return m_searching; }
    QString searchError() const { return m_searchError; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void search(const QString &name);
    // Re-read the config (after the launcher saved it); refreshes if the place changed.
    Q_INVOKABLE void reloadConfig();
    void setAutoRefresh(bool on) { on ? m_timer.start() : m_timer.stop(); }
    // Weather code (WMO) -> short English text and icon name (qrc :/launcher/weather/<icon>.png)
    static QString codeText(int code);
    static QString codeIcon(int code, bool day);

signals:
    void changed();
    void searchChanged();

private:
    bool apply(const QByteArray &json);
    void loadCache();

    QString m_configFile, m_cacheFile;
    QString m_place, m_units = QStringLiteral("celsius");
    QVariant m_lat, m_lon;
    QVariantMap m_current;
    QVariantList m_hourly, m_daily;
    QVariantMap m_air;
    QVariantList m_airHourly;
    void refreshAir();
    bool applyAir(const QByteArray &json);
    QDateTime m_updated;
    QString m_error;
    bool m_busy = false;
    QVariantList m_results;
    bool m_searching = false;
    QString m_searchError;
    QNetworkAccessManager m_net;
    QTimer m_timer;
};
