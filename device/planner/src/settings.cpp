#include "settings.h"

#include <QFile>
#include <QLocale>
#include <QSettings>

Settings::Settings(const QString &dataDir, QObject *parent) : QObject(parent), m_dir(dataDir) {}

QString Settings::path() const { return m_dir + QStringLiteral("/config.ini"); }

void Settings::bump()
{
    ++m_revision;
    emit changed();
}

QString Settings::deviceLocale()
{
    QString lang = QStringLiteral("en");
    QFile f(qEnvironmentVariable("PLANNER_GLOBAL_CFG", QStringLiteral("/mnt/ext1/system/config/global.cfg")));
    if (f.open(QIODevice::ReadOnly)) {
        while (!f.atEnd()) {
            const QByteArray line = f.readLine().trimmed();
            if (line.startsWith("language=")) {
                lang = QString::fromUtf8(line.mid(9)).trimmed();
                break;
            }
        }
    }
    // English: British conventions (24-hour clock, weeks start on Monday).
    if (lang.isEmpty() || lang == QLatin1String("en"))
        return QStringLiteral("en_GB");
    if (lang.contains(QLatin1Char('_')))
        return lang;
    return QLocale(lang).name();
}

QString Settings::locale() const
{
    const QString l = value(QStringLiteral("ui/locale")).toString().trimmed();
    return (l.isEmpty() || l == QLatin1String("auto")) ? deviceLocale() : l;
}

QString Settings::defaultView() const
{
    const QString v = value(QStringLiteral("ui/default_view"), QStringLiteral("week")).toString();
    static const QStringList ok{QStringLiteral("day"), QStringLiteral("week"), QStringLiteral("month"),
                                QStringLiteral("tasks")};
    return ok.contains(v) ? v : QStringLiteral("week");
}

int Settings::dayStartHour() const { return qBound(0, value(QStringLiteral("ui/day_start_hour"), 7).toInt(), 23); }
int Settings::dayEndHour() const { return qBound(1, value(QStringLiteral("ui/day_end_hour"), 22).toInt(), 24); }

QVariant Settings::value(const QString &key, const QVariant &fallback) const
{
    QSettings cfg(path(), QSettings::IniFormat);
    return cfg.value(key, fallback);
}

void Settings::setValue(const QString &key, const QVariant &v)
{
    {
        QSettings cfg(path(), QSettings::IniFormat);
        cfg.setValue(key, v);
    }
    bump();
}

QVariantList Settings::calendars() const
{
    QSettings cfg(path(), QSettings::IniFormat);
    QVariantList out;
    QStringList sections{QStringLiteral("proton")};
    for (int i = 1; i <= 20; ++i)
        sections << QStringLiteral("calendar%1").arg(i);
    for (const QString &s : sections) {
        const QString url = cfg.value(s + QStringLiteral("/ics_url")).toString().trimmed();
        if (url.isEmpty())
            continue;
        out.append(QVariantMap{
            {QStringLiteral("section"), s},
            {QStringLiteral("name"), cfg.value(s + QStringLiteral("/name")).toString()},
            {QStringLiteral("url"), url},
            {QStringLiteral("marker"), cfg.value(s + QStringLiteral("/marker")).toString()},
            {QStringLiteral("icon"), cfg.value(s + QStringLiteral("/icon")).toString()},
        });
    }
    return out;
}

void Settings::saveCalendar(const QString &section, const QString &name, const QString &url,
                            const QString &marker, const QString &icon)
{
    {
        QSettings cfg(path(), QSettings::IniFormat);
        cfg.beginGroup(section);
        cfg.setValue(QStringLiteral("name"), name.trimmed());
        cfg.setValue(QStringLiteral("ics_url"), url.trimmed());
        cfg.setValue(QStringLiteral("marker"), marker.trimmed());
        cfg.setValue(QStringLiteral("icon"), icon);
    }
    bump();
}

QString Settings::addCalendar(const QString &name, const QString &url, const QString &marker,
                              const QString &icon)
{
    QString section;
    {
        QSettings cfg(path(), QSettings::IniFormat);
        if (cfg.value(QStringLiteral("proton/ics_url")).toString().trimmed().isEmpty())
            section = QStringLiteral("proton");
        for (int i = 1; section.isEmpty() && i <= 20; ++i) {
            const QString s = QStringLiteral("calendar%1").arg(i);
            if (cfg.value(s + QStringLiteral("/ics_url")).toString().trimmed().isEmpty())
                section = s;
        }
    }
    if (!section.isEmpty())
        saveCalendar(section, name, url, marker, icon);
    return section;
}

void Settings::removeCalendar(const QString &section)
{
    {
        QSettings cfg(path(), QSettings::IniFormat);
        if (section == QLatin1String("proton")) {
            // Keep refresh_minutes, which applies to all calendars.
            for (const char *k : {"ics_url", "name", "marker", "icon"})
                cfg.remove(section + QLatin1Char('/') + QLatin1String(k));
        } else {
            cfg.remove(section);
        }
    }
    QFile::remove(m_dir + QStringLiteral("/cache/") + section + QStringLiteral(".ics"));
    bump();
}
