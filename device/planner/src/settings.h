#pragma once

#include <QObject>
#include <QVariantList>

// config.ini as seen by the settings screen. Everything the app reads from config.ini
// can be changed here; other code rereads its part after changed().
class Settings : public QObject
{
    Q_OBJECT
    // Effective UI language ("de_DE", "en_GB", ...): [ui] locale, or the device language
    // when that is empty or "auto".
    Q_PROPERTY(QString locale READ locale NOTIFY changed)
    Q_PROPERTY(QString defaultView READ defaultView NOTIFY changed)
    Q_PROPERTY(int dayStartHour READ dayStartHour NOTIFY changed)
    Q_PROPERTY(int dayEndHour READ dayEndHour NOTIFY changed)
    Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
    explicit Settings(const QString &dataDir, QObject *parent = nullptr);

    QString locale() const;
    QString defaultView() const;
    int dayStartHour() const;
    int dayEndHour() const;
    int revision() const { return m_revision; }

    // Generic access by "section/key".
    Q_INVOKABLE QVariant value(const QString &key, const QVariant &fallback = {}) const;
    Q_INVOKABLE void setValue(const QString &key, const QVariant &value);

    // Calendars: maps with section, name, url, marker, icon. [proton] first, then
    // [calendar1..20].
    Q_INVOKABLE QVariantList calendars() const;
    Q_INVOKABLE void saveCalendar(const QString &section, const QString &name, const QString &url,
                                  const QString &marker, const QString &icon);
    // Returns the new section name, or "" if all 20 are used.
    Q_INVOKABLE QString addCalendar(const QString &name, const QString &url,
                                    const QString &marker, const QString &icon);
    Q_INVOKABLE void removeCalendar(const QString &section);

    // Device UI language from /mnt/ext1/system/config/global.cfg, as a locale name.
    static QString deviceLocale();

signals:
    void changed();

private:
    QString path() const;
    void bump();

    QString m_dir;
    int m_revision = 0;
};
