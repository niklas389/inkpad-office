#include "taskstore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QSaveFile>
#include <QSettings>
#include <QTimeZone>
#include <QUuid>
#include <QXmlStreamReader>

#include <algorithm>
#include <functional>

extern "C" {
#include <ical.h>
}

namespace {

const QString kDav = QStringLiteral("DAV:");
const QString kCalDav = QStringLiteral("urn:ietf:params:xml:ns:caldav");

QString text(const char *s)
{
    return s ? QString::fromUtf8(s) : QString();
}

icaltimetype nowUtc()
{
    const QDateTime u = QDateTime::currentDateTimeUtc();
    icaltimetype t = icaltime_null_time();
    t.year = u.date().year();
    t.month = u.date().month();
    t.day = u.date().day();
    t.hour = u.time().hour();
    t.minute = u.time().minute();
    t.second = u.time().second();
    t.zone = icaltimezone_get_utc_timezone();
    return t;
}

icaltimetype dateValue(const QDate &d)
{
    icaltimetype t = icaltime_null_date();
    t.year = d.year();
    t.month = d.month();
    t.day = d.day();
    t.is_date = 1;
    return t;
}

QDate localDate(icaltimetype t, icalproperty *prop, icalcomponent *root)
{
    if (icaltime_is_null_time(t))
        return {};
    if (t.is_date)
        return QDate(t.year, t.month, t.day);
    if (!t.zone && !icaltime_is_utc(t) && prop) {
        if (icalparameter *p = icalproperty_get_first_parameter(prop, ICAL_TZID_PARAMETER)) {
            const char *id = icalparameter_get_tzid(p);
            icaltimezone *z = icalcomponent_get_timezone(root, id);
            if (!z)
                z = icaltimezone_get_builtin_timezone(id);
            t.zone = z;
        }
    }
    if (t.zone || icaltime_is_utc(t)) {
        const icaltimetype u = icaltime_convert_to_zone(t, icaltimezone_get_utc_timezone());
        return QDateTime(QDate(u.year, u.month, u.day), QTime(u.hour, u.minute, u.second), QTimeZone::UTC)
            .toLocalTime()
            .date();
    }
    return QDate(t.year, t.month, t.day);
}

void removeAll(icalcomponent *c, icalproperty_kind kind)
{
    while (icalproperty *p = icalcomponent_get_first_property(c, kind)) {
        icalcomponent_remove_property(c, p);
        icalproperty_free(p);
    }
}

// Parses `ics`, lets `edit` change the first VTODO, updates the change stamps and
// returns the serialised calendar. Returns an empty array if there is no VTODO.
QByteArray editIcs(const QByteArray &ics, const std::function<void(icalcomponent *)> &edit)
{
    icalcomponent *root = icalparser_parse_string(ics.constData());
    if (!root)
        return {};
    icalcomponent *todo = icalcomponent_isa(root) == ICAL_VTODO_COMPONENT
        ? root
        : icalcomponent_get_first_component(root, ICAL_VTODO_COMPONENT);
    QByteArray out;
    if (todo) {
        edit(todo);
        removeAll(todo, ICAL_DTSTAMP_PROPERTY);
        removeAll(todo, ICAL_LASTMODIFIED_PROPERTY);
        icalcomponent_add_property(todo, icalproperty_new_dtstamp(nowUtc()));
        icalcomponent_add_property(todo, icalproperty_new_lastmodified(nowUtc()));
        int seq = 0;
        if (icalproperty *s = icalcomponent_get_first_property(todo, ICAL_SEQUENCE_PROPERTY)) {
            seq = icalproperty_get_sequence(s);
            icalcomponent_remove_property(todo, s);
            icalproperty_free(s);
        }
        icalcomponent_add_property(todo, icalproperty_new_sequence(seq + 1));
        char *s = icalcomponent_as_ical_string_r(root);
        out = QByteArray(s);
        icalmemory_free_buffer(s);
    }
    icalcomponent_free(root);
    return out;
}

QString fileNameOf(const QString &href)
{
    return href.section(QLatin1Char('/'), -1);
}

// One <response> of a WebDAV multistatus.
struct DavResponse
{
    QString href;
    QString displayName, color, etag;
    QByteArray calendarData;
    bool isCalendar = false;
    QStringList components;
};

QList<DavResponse> parseMultistatus(const QByteArray &xml)
{
    QList<DavResponse> out;
    QXmlStreamReader r(xml);
    DavResponse cur;
    bool inResponse = false, inResourceType = false;
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) {
            const auto ns = r.namespaceUri();
            const auto name = r.name();
            if (ns == kDav && name == u"response") {
                cur = DavResponse();
                inResponse = true;
            } else if (!inResponse) {
                continue;
            } else if (ns == kDav && name == u"href" && cur.href.isEmpty()) {
                cur.href = QUrl::fromPercentEncoding(r.readElementText().trimmed().toUtf8());
            } else if (ns == kDav && name == u"displayname") {
                cur.displayName = r.readElementText().trimmed();
            } else if (ns == kDav && name == u"getetag") {
                cur.etag = r.readElementText().trimmed();
            } else if (ns == kDav && name == u"resourcetype") {
                inResourceType = true;
            } else if (inResourceType && ns == kCalDav && name == u"calendar") {
                cur.isCalendar = true;
            } else if (ns == kCalDav && name == u"comp") {
                cur.components << r.attributes().value(QStringLiteral("name")).toString().toUpper();
            } else if (ns == kCalDav && name == u"calendar-data") {
                cur.calendarData = r.readElementText().toUtf8();
            } else if (name == u"calendar-color") {
                cur.color = r.readElementText().trimmed();
            }
        } else if (r.isEndElement()) {
            if (r.namespaceUri() == kDav && r.name() == u"resourcetype")
                inResourceType = false;
            else if (r.namespaceUri() == kDav && r.name() == u"response") {
                out.append(cur);
                inResponse = false;
            }
        }
    }
    return out;
}

} // namespace

TaskStore::TaskStore(const QString &dataDir, QObject *parent)
    : QObject(parent), m_dir(dataDir)
{
    connect(&m_timer, &QTimer::timeout, this, &TaskStore::sync);
    readConfig();
    load();
    setStatus(configured() ? QStringLiteral("Tasks: saved copy")
                           : QStringLiteral("Tasks: no server set ([caldav] in config.ini)"));
}

void TaskStore::reloadConfig()
{
    const QUrl oldHome = m_home;
    readConfig();
    if (m_home != oldHome) {
        // Another server or account: the cached lists and tasks belong to the old one.
        // Changes not yet sent are dropped with them.
        m_lists.clear();
        m_tasks.clear();
        save();
        ++m_revision;
        emit changed();
    }
    if (configured())
        sync();
    else
        setStatus(QStringLiteral("Tasks: no server set ([caldav] in config.ini)"));
}

void TaskStore::readConfig()
{
    QSettings cfg(m_dir + QStringLiteral("/config.ini"), QSettings::IniFormat);
    QString url = cfg.value(QStringLiteral("caldav/url")).toString().trimmed();
    if (!url.isEmpty() && !url.endsWith(QLatin1Char('/')))
        url += QLatin1Char('/');
    m_home = QUrl(url);
    m_user = cfg.value(QStringLiteral("caldav/username")).toString();
    m_password = cfg.value(QStringLiteral("caldav/password")).toString();
    const int minutes = qMax(5, cfg.value(QStringLiteral("caldav/refresh_minutes"), 15).toInt());

    m_timer.setInterval(minutes * 60 * 1000);
    if (m_auto)
        m_timer.start();
}

void TaskStore::setStatus(const QString &s)
{
    m_status = s;
    qInfo().noquote() << "tasks:" << s;
    emit changed();
}

// ---------- persistence ----------

void TaskStore::reloadIfChanged()
{
    if (m_busy)
        return;
    // mtime and size: on FAT storage mtime has a 2-second resolution.
    const QFileInfo fi(m_dir + QStringLiteral("/cache/tasks.json"));
    if (fi.lastModified() == m_fileStamp && fi.size() == m_fileSize)
        return;
    m_lists.clear();
    m_tasks.clear();
    load();
    emit changed();
}

void TaskStore::load()
{
    QFile f(m_dir + QStringLiteral("/cache/tasks.json"));
    m_fileStamp = QFileInfo(f).lastModified();
    m_fileSize = QFileInfo(f).size();
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    for (const auto &v : o.value(QStringLiteral("lists")).toArray()) {
        const QJsonObject l = v.toObject();
        m_lists.append({l.value(QStringLiteral("id")).toString(), l.value(QStringLiteral("name")).toString(),
                        l.value(QStringLiteral("color")).toString()});
    }
    for (const auto &v : o.value(QStringLiteral("tasks")).toArray()) {
        const QJsonObject j = v.toObject();
        Task t;
        t.id = j.value(QStringLiteral("id")).toString();
        t.listId = j.value(QStringLiteral("listId")).toString();
        t.href = j.value(QStringLiteral("href")).toString();
        t.etag = j.value(QStringLiteral("etag")).toString();
        t.ics = j.value(QStringLiteral("ics")).toString().toUtf8();
        t.pending = Pending(j.value(QStringLiteral("pending")).toInt());
        parseFields(t);
        m_tasks.append(t);
    }
    m_lastSync = QDateTime::fromString(o.value(QStringLiteral("lastSync")).toString(), Qt::ISODate);
    ++m_revision;
}

void TaskStore::save() const
{
    QJsonArray lists, tasks;
    for (const auto &l : m_lists)
        lists.append(QJsonObject{{QStringLiteral("id"), l.id}, {QStringLiteral("name"), l.name},
                                 {QStringLiteral("color"), l.color}});
    for (const auto &t : m_tasks)
        tasks.append(QJsonObject{{QStringLiteral("id"), t.id},
                                 {QStringLiteral("listId"), t.listId},
                                 {QStringLiteral("href"), t.href},
                                 {QStringLiteral("etag"), t.etag},
                                 {QStringLiteral("ics"), QString::fromUtf8(t.ics)},
                                 {QStringLiteral("pending"), int(t.pending)}});
    QDir().mkpath(m_dir + QStringLiteral("/cache"));
    QSaveFile f(m_dir + QStringLiteral("/cache/tasks.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(QJsonObject{{QStringLiteral("lists"), lists},
                                          {QStringLiteral("tasks"), tasks},
                                          {QStringLiteral("lastSync"), m_lastSync.toString(Qt::ISODate)}})
                    .toJson(QJsonDocument::Compact));
        f.commit();
    }
    m_fileStamp = QFileInfo(f.fileName()).lastModified();
    m_fileSize = QFileInfo(f.fileName()).size();
}

// ---------- parsing and queries ----------

void TaskStore::parseFields(Task &t)
{
    icalcomponent *root = icalparser_parse_string(t.ics.constData());
    if (!root)
        return;
    icalcomponent *todo = icalcomponent_isa(root) == ICAL_VTODO_COMPONENT
        ? root
        : icalcomponent_get_first_component(root, ICAL_VTODO_COMPONENT);
    if (todo) {
        t.uid = text(icalcomponent_get_uid(todo));
        t.title = text(icalcomponent_get_summary(todo));
        t.notes = text(icalcomponent_get_description(todo));
        icalproperty *dueProp = icalcomponent_get_first_property(todo, ICAL_DUE_PROPERTY);
        t.due = dueProp ? localDate(icalproperty_get_due(dueProp), dueProp, root) : QDate();
        t.completed = icalcomponent_get_status(todo) == ICAL_STATUS_COMPLETED
            || icalcomponent_get_first_property(todo, ICAL_COMPLETED_PROPERTY);
        icalproperty *prio = icalcomponent_get_first_property(todo, ICAL_PRIORITY_PROPERTY);
        t.priority = prio ? icalproperty_get_priority(prio) : 0;
    }
    icalcomponent_free(root);
}

int TaskStore::pendingCount() const
{
    return int(std::count_if(m_tasks.begin(), m_tasks.end(), [](const Task &t) { return t.pending != Pending::None; }));
}

QVariantList TaskStore::lists() const
{
    QVariantList out;
    for (const auto &l : m_lists)
        out.append(QVariantMap{{QStringLiteral("id"), l.id}, {QStringLiteral("name"), l.name}});
    return out;
}

QVariantMap TaskStore::taskById(const QString &taskId) const
{
    for (const Task &t : m_tasks)
        if (t.id == taskId && t.pending != Pending::Delete)
            return toMap(t);
    return {};
}

QVariantMap TaskStore::toMap(const Task &t) const
{
    return {
        {QStringLiteral("id"), t.id},
        {QStringLiteral("listId"), t.listId},
        {QStringLiteral("title"), t.title.isEmpty() ? QStringLiteral("(no title)") : t.title},
        {QStringLiteral("notes"), t.notes},
        {QStringLiteral("due"), t.due.isValid() ? QVariant(QDateTime(t.due, QTime(12, 0))) : QVariant()},
        {QStringLiteral("hasDue"), t.due.isValid()},
        {QStringLiteral("completed"), t.completed},
        {QStringLiteral("priority"), t.priority},
        {QStringLiteral("pending"), t.pending != Pending::None},
    };
}

static bool taskOrder(const QVariantMap &a, const QVariantMap &b)
{
    if (a.value("completed").toBool() != b.value("completed").toBool())
        return !a.value("completed").toBool();
    const bool ad = a.value("hasDue").toBool(), bd = b.value("hasDue").toBool();
    if (ad != bd)
        return ad; // tasks with a due date first
    if (ad && a.value("due") != b.value("due"))
        return a.value("due").toDateTime() < b.value("due").toDateTime();
    // RFC 5545 priority: 1 highest, 9 lowest, 0 undefined.
    const int ap = a.value("priority").toInt() ?: 10, bp = b.value("priority").toInt() ?: 10;
    if (ap != bp)
        return ap < bp;
    return a.value("title").toString().localeAwareCompare(b.value("title").toString()) < 0;
}

static QVariantList sorted(QList<QVariantMap> maps)
{
    std::sort(maps.begin(), maps.end(), taskOrder);
    QVariantList out;
    for (auto &m : maps)
        out.append(m);
    return out;
}

QVariantList TaskStore::tasksOf(const QString &listId, bool includeCompleted) const
{
    QList<QVariantMap> maps;
    for (const auto &t : m_tasks)
        if (t.pending != Pending::Delete && (listId.isEmpty() || t.listId == listId)
            && (includeCompleted || !t.completed))
            maps.append(toMap(t));
    return sorted(maps);
}

QVariantList TaskStore::tasksDue(const QDate &day, bool includeOverdue) const
{
    QList<QVariantMap> maps;
    for (const auto &t : m_tasks)
        if (t.pending != Pending::Delete && !t.completed && t.due.isValid()
            && (t.due == day || (includeOverdue && t.due < day)))
            maps.append(toMap(t));
    return sorted(maps);
}

QVariantList TaskStore::countsPerDay(const QDate &from, int days) const
{
    QList<int> counts(days, 0);
    for (const auto &t : m_tasks) {
        if (t.pending == Pending::Delete || t.completed || !t.due.isValid())
            continue;
        const qint64 i = from.daysTo(t.due);
        if (i >= 0 && i < days)
            ++counts[i];
    }
    QVariantList out;
    for (int c : counts)
        out.append(c);
    return out;
}

TaskStore::Task *TaskStore::find(const QString &id)
{
    for (auto &t : m_tasks)
        if (t.id == id)
            return &t;
    return nullptr;
}

// ---------- local changes ----------

QString TaskStore::add(const QString &listId, const QString &title, const QVariant &dueValue)
{
    reloadIfChanged();
    const QDate due = dueValue.toDate();
    if (title.trimmed().isEmpty() || listId.isEmpty())
        return {};
    const QString uid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    icalcomponent *cal = icalcomponent_new(ICAL_VCALENDAR_COMPONENT);
    icalcomponent_add_property(cal, icalproperty_new_version("2.0"));
    icalcomponent_add_property(cal, icalproperty_new_prodid("-//inkpad-office//planner//EN"));
    icalcomponent *todo = icalcomponent_new(ICAL_VTODO_COMPONENT);
    icalcomponent_add_property(todo, icalproperty_new_uid(uid.toUtf8().constData()));
    icalcomponent_add_property(todo, icalproperty_new_created(nowUtc()));
    icalcomponent_add_property(todo, icalproperty_new_summary(title.trimmed().toUtf8().constData()));
    icalcomponent_add_property(todo, icalproperty_new_status(ICAL_STATUS_NEEDSACTION));
    if (due.isValid())
        icalcomponent_add_property(todo, icalproperty_new_due(dateValue(due)));
    icalcomponent_add_component(cal, todo);
    char *s = icalcomponent_as_ical_string_r(cal);
    const QByteArray raw(s);
    icalmemory_free_buffer(s);
    icalcomponent_free(cal);

    Task t;
    t.listId = listId;
    t.href = listId + uid + QStringLiteral(".ics");
    t.id = t.href;
    t.ics = editIcs(raw, [](icalcomponent *) {}); // adds DTSTAMP, LAST-MODIFIED, SEQUENCE
    t.pending = Pending::Put;
    parseFields(t);
    m_tasks.append(t);
    ++m_revision;
    save();
    emit changed();
    QTimer::singleShot(1500, this, &TaskStore::sync);
    return t.id;
}

void TaskStore::setCompleted(const QString &taskId, bool completed)
{
    reloadIfChanged();
    Task *t = find(taskId);
    if (!t || t->completed == completed)
        return;
    t->ics = editIcs(t->ics, [completed](icalcomponent *todo) {
        removeAll(todo, ICAL_STATUS_PROPERTY);
        removeAll(todo, ICAL_COMPLETED_PROPERTY);
        removeAll(todo, ICAL_PERCENTCOMPLETE_PROPERTY);
        icalcomponent_add_property(todo, icalproperty_new_status(completed ? ICAL_STATUS_COMPLETED
                                                                           : ICAL_STATUS_NEEDSACTION));
        if (completed) {
            icalcomponent_add_property(todo, icalproperty_new_completed(nowUtc()));
            icalcomponent_add_property(todo, icalproperty_new_percentcomplete(100));
        }
    });
    t->pending = Pending::Put;
    parseFields(*t);
    ++m_revision;
    save();
    emit changed();
    QTimer::singleShot(1500, this, &TaskStore::sync);
}

void TaskStore::update(const QString &taskId, const QString &title, const QString &notes,
                       const QVariant &dueValue)
{
    reloadIfChanged();
    const QDate due = dueValue.toDate();
    Task *t = find(taskId);
    if (!t)
        return;
    t->ics = editIcs(t->ics, [&](icalcomponent *todo) {
        removeAll(todo, ICAL_SUMMARY_PROPERTY);
        icalcomponent_add_property(todo, icalproperty_new_summary(title.trimmed().toUtf8().constData()));
        removeAll(todo, ICAL_DESCRIPTION_PROPERTY);
        if (!notes.trimmed().isEmpty())
            icalcomponent_add_property(todo, icalproperty_new_description(notes.toUtf8().constData()));
        removeAll(todo, ICAL_DUE_PROPERTY);
        if (due.isValid()) {
            icalcomponent_add_property(todo, icalproperty_new_due(dateValue(due)));
            // RFC 5545: DUE must not be before DTSTART.
            if (icalproperty *s = icalcomponent_get_first_property(todo, ICAL_DTSTART_PROPERTY)) {
                const icaltimetype st = icalproperty_get_dtstart(s);
                if (QDate(st.year, st.month, st.day) > due) {
                    icalcomponent_remove_property(todo, s);
                    icalproperty_free(s);
                }
            }
        }
    });
    t->pending = Pending::Put;
    parseFields(*t);
    ++m_revision;
    save();
    emit changed();
    QTimer::singleShot(1500, this, &TaskStore::sync);
}

void TaskStore::remove(const QString &taskId)
{
    reloadIfChanged();
    Task *t = find(taskId);
    if (!t)
        return;
    if (t->etag.isEmpty() && t->pending == Pending::Put) {
        // Never reached the server: drop it locally.
        m_tasks.removeIf([&](const Task &x) { return x.id == taskId; });
    } else {
        t->pending = Pending::Delete;
    }
    ++m_revision;
    save();
    emit changed();
    QTimer::singleShot(1500, this, &TaskStore::sync);
}

// ---------- sync ----------

QNetworkRequest TaskStore::request(const QUrl &url) const
{
    QNetworkRequest req(url);
    req.setTransferTimeout(30000);
    req.setRawHeader("Authorization",
                     "Basic " + (m_user + QLatin1Char(':') + m_password).toUtf8().toBase64());
    req.setRawHeader("User-Agent", "inkpad-planner");
    return req;
}

void TaskStore::sync()
{
    if (!configured() || m_busy)
        return;
    reloadIfChanged();
    m_busy = true;
    m_conflicts.clear();
    m_syncError.clear();
    setStatus(QStringLiteral("Tasks: syncing..."));
    discoverLists();
}

void TaskStore::finishSync(const QString &message)
{
    m_busy = false;
    if (m_syncError.isEmpty())
        m_lastSync = QDateTime::currentDateTime();
    ++m_revision;
    save();
    setStatus(message);
}

static QString httpError(QNetworkReply *reply)
{
    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (code == 401)
        return QStringLiteral("login failed (check username and password)");
    return code ? QStringLiteral("HTTP %1").arg(code) : reply->errorString();
}

void TaskStore::discoverLists()
{
    QNetworkRequest req = request(m_home);
    req.setRawHeader("Depth", "1");
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/xml; charset=utf-8");
    const QByteArray body =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
        "<d:propfind xmlns:d=\"DAV:\" xmlns:c=\"urn:ietf:params:xml:ns:caldav\" "
        "xmlns:a=\"http://apple.com/ns/ical/\"><d:prop><d:displayname/><d:resourcetype/>"
        "<c:supported-calendar-component-set/><a:calendar-color/></d:prop></d:propfind>";
    QNetworkReply *reply = m_net.sendCustomRequest(req, "PROPFIND", body);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            m_syncError = httpError(reply);
            finishSync(QStringLiteral("Tasks: sync failed (%1)").arg(m_syncError));
            return;
        }
        QList<TaskList> lists;
        for (const DavResponse &r : parseMultistatus(reply->readAll())) {
            if (!r.isCalendar || !r.components.contains(QStringLiteral("VTODO")))
                continue;
            const QString path = m_home.resolved(QUrl(r.href)).path();
            lists.append({path.endsWith(QLatin1Char('/')) ? path : path + QLatin1Char('/'),
                          r.displayName.isEmpty() ? fileNameOf(path.chopped(1)) : r.displayName, r.color});
        }
        std::sort(lists.begin(), lists.end(),
                  [](const TaskList &a, const TaskList &b) { return a.name.localeAwareCompare(b.name) < 0; });
        m_lists = lists;
        qInfo() << "tasks:" << m_lists.size() << "task lists on the server";
        pushNext();
    });
}

void TaskStore::pushNext()
{
    auto it = std::find_if(m_tasks.begin(), m_tasks.end(), [](const Task &t) { return t.pending != Pending::None; });
    if (it == m_tasks.end()) {
        m_pullQueue.clear();
        for (const auto &l : m_lists)
            m_pullQueue << l.id;
        pullNext();
        return;
    }
    const QString id = it->id;
    QNetworkRequest req = request(m_home.resolved(QUrl(it->href)));
    QNetworkReply *reply;
    if (it->pending == Pending::Delete) {
        if (!it->etag.isEmpty())
            req.setRawHeader("If-Match", it->etag.toUtf8());
        reply = m_net.deleteResource(req);
    } else {
        req.setHeader(QNetworkRequest::ContentTypeHeader, "text/calendar; charset=utf-8");
        if (it->etag.isEmpty())
            req.setRawHeader("If-None-Match", "*");
        else
            req.setRawHeader("If-Match", it->etag.toUtf8());
        reply = m_net.put(req, it->ics);
    }
    connect(reply, &QNetworkReply::finished, this, [this, reply, id] {
        reply->deleteLater();
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        Task *t = find(id);
        if (!t) {
            pushNext();
            return;
        }
        if (code == 412) {
            // Changed or created elsewhere meanwhile: keep the server version.
            m_conflicts << t->title;
            t->pending = Pending::None;
        } else if (t->pending == Pending::Delete && (code == 404 || reply->error() == QNetworkReply::NoError)) {
            m_tasks.removeIf([&](const Task &x) { return x.id == id; });
        } else if (reply->error() == QNetworkReply::NoError) {
            t->etag = QString::fromUtf8(reply->rawHeader("ETag"));
            t->pending = Pending::None;
        } else {
            m_syncError = httpError(reply);
            finishSync(QStringLiteral("Tasks: could not send changes (%1); will retry").arg(m_syncError));
            return;
        }
        save();
        pushNext();
    });
}

void TaskStore::pullNext()
{
    if (m_pullQueue.isEmpty()) {
        // Drop tasks of lists that no longer exist on the server.
        m_tasks.removeIf([this](const Task &t) {
            return std::none_of(m_lists.begin(), m_lists.end(), [&](const TaskList &l) { return l.id == t.listId; });
        });
        finishSync(m_conflicts.isEmpty()
                       ? QStringLiteral("Tasks up to date")
                       : QStringLiteral("Tasks up to date; changed elsewhere, server version kept: %1")
                             .arg(m_conflicts.join(QStringLiteral(", "))));
        return;
    }
    const QString listId = m_pullQueue.takeFirst();
    QNetworkRequest req = request(m_home.resolved(QUrl(listId)));
    req.setRawHeader("Depth", "1");
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/xml; charset=utf-8");
    const QByteArray body =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
        "<c:calendar-query xmlns:d=\"DAV:\" xmlns:c=\"urn:ietf:params:xml:ns:caldav\">"
        "<d:prop><d:getetag/><c:calendar-data/></d:prop>"
        "<c:filter><c:comp-filter name=\"VCALENDAR\"><c:comp-filter name=\"VTODO\"/></c:comp-filter></c:filter>"
        "</c:calendar-query>";
    QNetworkReply *reply = m_net.sendCustomRequest(req, "REPORT", body);
    connect(reply, &QNetworkReply::finished, this, [this, reply, listId] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            m_syncError = httpError(reply);
            finishSync(QStringLiteral("Tasks: sync failed (%1)").arg(m_syncError));
            return;
        }
        // All pending changes were sent before pulling, so the server copy is authoritative.
        QList<Task> fresh;
        for (const DavResponse &r : parseMultistatus(reply->readAll())) {
            if (r.calendarData.isEmpty())
                continue;
            Task t;
            t.listId = listId;
            t.href = m_home.resolved(QUrl(r.href)).path();
            t.id = t.href;
            t.etag = r.etag;
            t.ics = r.calendarData;
            parseFields(t);
            fresh.append(t);
        }
        m_tasks.removeIf([&](const Task &t) { return t.listId == listId && t.pending == Pending::None; });
        for (auto &t : fresh)
            if (!find(t.id))
                m_tasks.append(t);
        pullNext();
    });
}
