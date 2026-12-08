#include "weather.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QSaveFile>
#include <QUrlQuery>

Weather::Weather(QString configFile, QString cacheFile, QObject *parent)
    : QObject(parent), m_configFile(std::move(configFile)), m_cacheFile(std::move(cacheFile))
{
    m_timer.setInterval(30 * 60 * 1000);
    connect(&m_timer, &QTimer::timeout, this, &Weather::refresh);
    reloadConfig();
    loadCache();
}

void Weather::reloadConfig()
{
    QFile f(m_configFile);
    QJsonObject w;
    if (f.open(QIODevice::ReadOnly))
        w = QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("weather")).toObject();
    const QVariant lat = w.contains(QStringLiteral("latitude")) ? QVariant(w.value(QStringLiteral("latitude")).toDouble()) : QVariant();
    const QVariant lon = w.contains(QStringLiteral("longitude")) ? QVariant(w.value(QStringLiteral("longitude")).toDouble()) : QVariant();
    const QString units = w.value(QStringLiteral("units")).toString() == QLatin1String("fahrenheit")
                              ? QStringLiteral("fahrenheit") : QStringLiteral("celsius");
    const bool moved = lat != m_lat || lon != m_lon || units != m_units;
    m_place = w.value(QStringLiteral("name")).toString();
    m_lat = lat;
    m_lon = lon;
    m_units = units;
    if (moved) {
        m_current.clear();
        m_hourly.clear();
        m_daily.clear();
        m_air.clear();
        m_airHourly.clear();
        QFile::remove(m_cacheFile + QStringLiteral(".air"));
        m_updated = QDateTime();
        if (configured())
            QTimer::singleShot(0, this, &Weather::refresh);
    }
    emit changed();
}

void Weather::loadCache()
{
    QFile f(m_cacheFile);
    if (!configured() || !f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    // The cache belongs to a place and unit; ignore it after a change.
    if (o.value(QStringLiteral("latitude")).toDouble() != m_lat.toDouble()
        || o.value(QStringLiteral("longitude")).toDouble() != m_lon.toDouble()
        || o.value(QStringLiteral("units")).toString() != m_units)
        return;
    QFile air(m_cacheFile + QStringLiteral(".air"));
    if (air.open(QIODevice::ReadOnly))
        applyAir(air.readAll());
    if (apply(QJsonDocument(o.value(QStringLiteral("forecast")).toObject()).toJson()))
        m_updated = QDateTime::fromString(o.value(QStringLiteral("fetched")).toString(), Qt::ISODate);
    emit changed();
}

void Weather::refresh()
{
    if (!configured() || m_busy)
        return;
    m_busy = true;
    emit changed();
    refreshAir();
    QUrl url(QStringLiteral("https://api.open-meteo.com/v1/forecast"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("latitude"), QString::number(m_lat.toDouble(), 'f', 4));
    q.addQueryItem(QStringLiteral("longitude"), QString::number(m_lon.toDouble(), 'f', 4));
    q.addQueryItem(QStringLiteral("current"), QStringLiteral("temperature_2m,apparent_temperature,relative_humidity_2m,weather_code,"
                                                             "wind_speed_10m,wind_direction_10m,wind_gusts_10m,pressure_msl,"
                                                             "precipitation,cloud_cover,visibility,dew_point_2m,is_day"));
    q.addQueryItem(QStringLiteral("hourly"), QStringLiteral("temperature_2m,weather_code,is_day,precipitation_probability,uv_index"));
    q.addQueryItem(QStringLiteral("daily"), QStringLiteral("weather_code,temperature_2m_max,temperature_2m_min,sunrise,sunset,"
                                                           "uv_index_max,precipitation_sum,precipitation_probability_max,"
                                                           "wind_speed_10m_max"));
    q.addQueryItem(QStringLiteral("forecast_days"), QStringLiteral("7"));
    q.addQueryItem(QStringLiteral("forecast_hours"), QStringLiteral("24"));
    q.addQueryItem(QStringLiteral("timezone"), QStringLiteral("auto"));
    if (m_units == QLatin1String("fahrenheit")) {
        q.addQueryItem(QStringLiteral("temperature_unit"), QStringLiteral("fahrenheit"));
        q.addQueryItem(QStringLiteral("wind_speed_unit"), QStringLiteral("mph"));
        q.addQueryItem(QStringLiteral("precipitation_unit"), QStringLiteral("inch"));
    }
    url.setQuery(q);
    QNetworkRequest req(url);
    req.setTransferTimeout(30000);
    QNetworkReply *r = m_net.get(req);
    const double lat = m_lat.toDouble(), lon = m_lon.toDouble();
    const QString units = m_units;
    connect(r, &QNetworkReply::finished, this, [=] {
        r->deleteLater();
        m_busy = false;
        const QByteArray body = r->readAll();
        if (r->error() != QNetworkReply::NoError) {
            const int http = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            m_error = http ? QStringLiteral("Weather update failed (HTTP %1)").arg(http)
                           : QStringLiteral("Weather update failed (%1)").arg(r->errorString());
        } else if (lat != m_lat.toDouble() || lon != m_lon.toDouble() || units != m_units) {
            // place changed while loading; a new refresh is on its way
        } else if (apply(body)) {
            m_error.clear();
            m_updated = QDateTime::currentDateTime();
            QDir().mkpath(QFileInfo(m_cacheFile).absolutePath());
            QSaveFile out(m_cacheFile);
            if (out.open(QIODevice::WriteOnly)) {
                out.write(QJsonDocument(QJsonObject{
                    {QStringLiteral("latitude"), lat}, {QStringLiteral("longitude"), lon},
                    {QStringLiteral("units"), units},
                    {QStringLiteral("fetched"), m_updated.toString(Qt::ISODate)},
                    {QStringLiteral("forecast"), QJsonDocument::fromJson(body).object()}}).toJson(QJsonDocument::Compact));
                out.commit();
            }
        } else {
            m_error = QStringLiteral("Weather: unexpected answer from Open-Meteo");
        }
        if (!m_error.isEmpty())
            qWarning().noquote() << m_error;
        emit changed();
    });
}

bool Weather::apply(const QByteArray &json)
{
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    const QJsonObject cur = o.value(QStringLiteral("current")).toObject();
    if (cur.isEmpty())
        return false;
    const int code = cur.value(QStringLiteral("weather_code")).toInt();
    const bool day = cur.value(QStringLiteral("is_day")).toInt(1) == 1;
    auto num = [](const QJsonObject &o, const char *k) {
        const QJsonValue v = o.value(QLatin1String(k));
        return v.isDouble() ? QVariant(v.toDouble()) : QVariant();
    };
    m_current = {
        {QStringLiteral("feelsLike"), num(cur, "apparent_temperature")},
        {QStringLiteral("humidity"), num(cur, "relative_humidity_2m")},
        {QStringLiteral("dewPoint"), num(cur, "dew_point_2m")},
        {QStringLiteral("windDirection"), num(cur, "wind_direction_10m")},
        {QStringLiteral("gusts"), num(cur, "wind_gusts_10m")},
        {QStringLiteral("pressure"), num(cur, "pressure_msl")},
        {QStringLiteral("precipitation"), num(cur, "precipitation")},
        {QStringLiteral("cloudCover"), num(cur, "cloud_cover")},
        {QStringLiteral("visibility"), num(cur, "visibility")},
        {QStringLiteral("temperature"), cur.value(QStringLiteral("temperature_2m")).toDouble()},
        {QStringLiteral("code"), code},
        {QStringLiteral("isDay"), day},
        {QStringLiteral("wind"), cur.value(QStringLiteral("wind_speed_10m")).toDouble()},
        {QStringLiteral("text"), codeText(code)},
        {QStringLiteral("icon"), codeIcon(code, day)},
    };
    m_hourly.clear();
    const QJsonObject h = o.value(QStringLiteral("hourly")).toObject();
    const QJsonArray ht = h.value(QStringLiteral("time")).toArray();
    const QJsonArray htemp = h.value(QStringLiteral("temperature_2m")).toArray();
    const QJsonArray hcode = h.value(QStringLiteral("weather_code")).toArray();
    const QJsonArray hday = h.value(QStringLiteral("is_day")).toArray();
    const QJsonArray hprob = h.value(QStringLiteral("precipitation_probability")).toArray();
    for (int i = 0; i < ht.size(); ++i) {
        const int c = hcode.at(i).toInt();
        m_hourly << QVariantMap{
            {QStringLiteral("time"), QDateTime::fromString(ht.at(i).toString(), Qt::ISODate)},
            {QStringLiteral("temperature"), htemp.at(i).toDouble()},
            {QStringLiteral("code"), c},
            {QStringLiteral("icon"), codeIcon(c, hday.at(i).toInt(1) == 1)},
            {QStringLiteral("rainChance"), hprob.at(i).isDouble() ? QVariant(hprob.at(i).toDouble()) : QVariant()},
            {QStringLiteral("uv"), h.value(QStringLiteral("uv_index")).toArray().at(i).isDouble()
                                       ? QVariant(h.value(QStringLiteral("uv_index")).toArray().at(i).toDouble()) : QVariant()},
        };
    }
    m_daily.clear();
    const QJsonObject d = o.value(QStringLiteral("daily")).toObject();
    const QJsonArray dt = d.value(QStringLiteral("time")).toArray();
    const QJsonArray dmax = d.value(QStringLiteral("temperature_2m_max")).toArray();
    const QJsonArray dmin = d.value(QStringLiteral("temperature_2m_min")).toArray();
    const QJsonArray dcode = d.value(QStringLiteral("weather_code")).toArray();
    auto at = [&d](const char *k, int i) {
        const QJsonValue v = d.value(QLatin1String(k)).toArray().at(i);
        return v.isDouble() ? QVariant(v.toDouble())
             : v.isString() ? QVariant(QDateTime::fromString(v.toString(), Qt::ISODate)) : QVariant();
    };
    for (int i = 0; i < dt.size(); ++i) {
        const int c = dcode.at(i).toInt();
        m_daily << QVariantMap{
            {QStringLiteral("date"), QDateTime(QDate::fromString(dt.at(i).toString(), Qt::ISODate), QTime(12, 0))},
            {QStringLiteral("max"), dmax.at(i).toDouble()},
            {QStringLiteral("min"), dmin.at(i).toDouble()},
            {QStringLiteral("code"), c},
            {QStringLiteral("icon"), codeIcon(c, true)},
            {QStringLiteral("text"), codeText(c)},
            {QStringLiteral("sunrise"), at("sunrise", i)},
            {QStringLiteral("sunset"), at("sunset", i)},
            {QStringLiteral("uv"), at("uv_index_max", i)},
            {QStringLiteral("rain"), at("precipitation_sum", i)},
            {QStringLiteral("rainChance"), at("precipitation_probability_max", i)},
            {QStringLiteral("windMax"), at("wind_speed_10m_max", i)},
        };
    }
    return true;
}

void Weather::search(const QString &name)
{
    const QString n = name.trimmed();
    if (n.size() < 2)
        return;
    QUrl url(QStringLiteral("https://geocoding-api.open-meteo.com/v1/search"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("name"), n);
    q.addQueryItem(QStringLiteral("count"), QStringLiteral("10"));
    q.addQueryItem(QStringLiteral("language"), QStringLiteral("en"));
    q.addQueryItem(QStringLiteral("format"), QStringLiteral("json"));
    url.setQuery(q);
    QNetworkRequest req(url);
    req.setTransferTimeout(20000);
    m_searching = true;
    m_searchError.clear();
    emit searchChanged();
    QNetworkReply *r = m_net.get(req);
    connect(r, &QNetworkReply::finished, this, [this, r] {
        r->deleteLater();
        m_searching = false;
        m_results.clear();
        if (r->error() != QNetworkReply::NoError) {
            m_searchError = QStringLiteral("Search failed (%1)").arg(r->errorString());
        } else {
            const QJsonArray a = QJsonDocument::fromJson(r->readAll()).object().value(QStringLiteral("results")).toArray();
            for (const auto &v : a) {
                const QJsonObject p = v.toObject();
                QStringList detail;
                for (const char *k : {"admin1", "country"}) {
                    const QString s = p.value(QLatin1String(k)).toString();
                    if (!s.isEmpty() && !detail.contains(s))
                        detail << s;
                }
                m_results << QVariantMap{
                    {QStringLiteral("name"), p.value(QStringLiteral("name")).toString()},
                    {QStringLiteral("detail"), detail.join(QStringLiteral(", "))},
                    {QStringLiteral("latitude"), p.value(QStringLiteral("latitude")).toDouble()},
                    {QStringLiteral("longitude"), p.value(QStringLiteral("longitude")).toDouble()},
                };
            }
            if (m_results.isEmpty())
                m_searchError = QStringLiteral("No place found");
        }
        emit searchChanged();
    });
}

QString Weather::codeText(int c)
{
    switch (c) {
    case 0: return QStringLiteral("Clear");
    case 1: return QStringLiteral("Mainly clear");
    case 2: return QStringLiteral("Partly cloudy");
    case 3: return QStringLiteral("Overcast");
    case 45: case 48: return QStringLiteral("Fog");
    case 51: case 53: case 55: return QStringLiteral("Drizzle");
    case 56: case 57: return QStringLiteral("Freezing drizzle");
    case 61: return QStringLiteral("Light rain");
    case 63: return QStringLiteral("Rain");
    case 65: return QStringLiteral("Heavy rain");
    case 66: case 67: return QStringLiteral("Freezing rain");
    case 71: return QStringLiteral("Light snow");
    case 73: return QStringLiteral("Snow");
    case 75: return QStringLiteral("Heavy snow");
    case 77: return QStringLiteral("Snow grains");
    case 80: case 81: case 82: return QStringLiteral("Rain showers");
    case 85: case 86: return QStringLiteral("Snow showers");
    case 95: return QStringLiteral("Thunderstorm");
    case 96: case 99: return QStringLiteral("Thunderstorm, hail");
    default: return QString();
    }
}

QString Weather::codeIcon(int c, bool day)
{
    if (c <= 1) return day ? QStringLiteral("clear") : QStringLiteral("night");
    if (c == 2) return day ? QStringLiteral("partly") : QStringLiteral("partly_night");
    if (c == 3) return QStringLiteral("cloudy");
    if (c == 45 || c == 48) return QStringLiteral("fog");
    if ((c >= 71 && c <= 77) || c == 85 || c == 86) return QStringLiteral("snow");
    if (c >= 95) return QStringLiteral("thunder");
    if (c >= 51) return QStringLiteral("rain");
    return QStringLiteral("cloudy");
}

// Air quality: separate Open-Meteo API; cached next to the forecast (<cache>.air).
void Weather::refreshAir()
{
    QUrl url(QStringLiteral("https://air-quality-api.open-meteo.com/v1/air-quality"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("latitude"), QString::number(m_lat.toDouble(), 'f', 4));
    q.addQueryItem(QStringLiteral("longitude"), QString::number(m_lon.toDouble(), 'f', 4));
    q.addQueryItem(QStringLiteral("current"), QStringLiteral("european_aqi,us_aqi,pm2_5,pm10,nitrogen_dioxide,ozone,sulphur_dioxide,carbon_monoxide"));
    q.addQueryItem(QStringLiteral("hourly"), QStringLiteral("european_aqi"));
    q.addQueryItem(QStringLiteral("forecast_hours"), QStringLiteral("24"));
    q.addQueryItem(QStringLiteral("timezone"), QStringLiteral("auto"));
    url.setQuery(q);
    QNetworkRequest req(url);
    req.setTransferTimeout(30000);
    QNetworkReply *r = m_net.get(req);
    connect(r, &QNetworkReply::finished, this, [this, r] {
        r->deleteLater();
        const QByteArray body = r->readAll();
        if (r->error() != QNetworkReply::NoError) {
            qWarning() << "air quality update failed:" << r->errorString();
            return;
        }
        if (applyAir(body)) {
            QSaveFile out(m_cacheFile + QStringLiteral(".air"));
            if (out.open(QIODevice::WriteOnly)) {
                out.write(body);
                out.commit();
            }
            emit changed();
        }
    });
}

bool Weather::applyAir(const QByteArray &json)
{
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    const QJsonObject c = o.value(QStringLiteral("current")).toObject();
    if (c.isEmpty())
        return false;
    auto num = [&c](const char *k) {
        const QJsonValue v = c.value(QLatin1String(k));
        return v.isDouble() ? QVariant(v.toDouble()) : QVariant();
    };
    const double aqi = c.value(QStringLiteral("european_aqi")).toDouble(-1);
    // European AQI bands
    const QString label = aqi < 0 ? QString() : aqi <= 20 ? QStringLiteral("Good") : aqi <= 40 ? QStringLiteral("Fair")
                        : aqi <= 60 ? QStringLiteral("Moderate") : aqi <= 80 ? QStringLiteral("Poor")
                        : aqi <= 100 ? QStringLiteral("Very poor") : QStringLiteral("Extremely poor");
    m_air = {
        {QStringLiteral("europeanAqi"), num("european_aqi")}, {QStringLiteral("usAqi"), num("us_aqi")},
        {QStringLiteral("pm2_5"), num("pm2_5")}, {QStringLiteral("pm10"), num("pm10")},
        {QStringLiteral("no2"), num("nitrogen_dioxide")}, {QStringLiteral("o3"), num("ozone")},
        {QStringLiteral("so2"), num("sulphur_dioxide")}, {QStringLiteral("co"), num("carbon_monoxide")},
        {QStringLiteral("label"), label},
    };
    m_airHourly.clear();
    const QJsonObject h = o.value(QStringLiteral("hourly")).toObject();
    const QJsonArray t = h.value(QStringLiteral("time")).toArray();
    const QJsonArray a = h.value(QStringLiteral("european_aqi")).toArray();
    for (int i = 0; i < t.size(); ++i)
        m_airHourly << QVariantMap{{QStringLiteral("time"), QDateTime::fromString(t.at(i).toString(), Qt::ISODate)},
                                   {QStringLiteral("aqi"), a.at(i).isDouble() ? QVariant(a.at(i).toDouble()) : QVariant()}};
    return true;
}
