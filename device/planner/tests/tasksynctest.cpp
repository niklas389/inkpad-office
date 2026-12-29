// Integration test of TaskStore against a real CalDAV server (Radicale).
// Usage: tasksynctest <dataDir>   (dataDir/config.ini holds [caldav]; see run-tasksync.sh)
// Verifies: list discovery, pull, create, complete, edit, delete, offline queue,
// and the conflict rule (server wins on 412).
#include "taskstore.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QEventLoop>
#include <QProcess>
#include <QTimer>
#include <cstdio>

static int failures = 0;
static void check(bool ok, const char *what)
{
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++failures;
}

static void waitSync(TaskStore &s)
{
    QEventLoop loop;
    QTimer guard;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&s, &TaskStore::changed, &loop, [&] {
        if (!s.busy())
            loop.quit();
    });
    guard.start(15000);
    s.sync();
    if (s.busy())
        loop.exec();
}

static QVariantMap byTitle(const QVariantList &l, const QString &title)
{
    for (const auto &v : l)
        if (v.toMap().value("title").toString() == title)
            return v.toMap();
    return {};
}

// Runs a shell command (curl against the server) for out-of-band changes.
static QString sh(const QString &cmd)
{
    QProcess p;
    p.start("sh", {"-c", cmd});
    p.waitForFinished(15000);
    return QString::fromUtf8(p.readAllStandardOutput());
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QString dir = argv[1];
    const QString base = qEnvironmentVariable("DAV_BASE"); // e.g. http://niklas:test@127.0.0.1:5232/niklas/
    {
        TaskStore s(dir);
        waitSync(s);
        check(s.status() == "Tasks up to date", "first sync succeeds");
        check(s.lists().size() == 2, "two task lists discovered (calendar collection ignored)");
        const QString listId = s.lists().value(0).toMap().value("id").toString();
        check(byTitle(s.tasksOf(QString(), false), "Seeded task").value("hasDue").toBool(), "seeded task pulled with due date");

        const QString id = s.add(listId, "Buy milk", QDate(2026, 12, 8));
        check(s.pendingCount() == 1, "new task pending before sync");
        waitSync(s);
        check(s.pendingCount() == 0, "new task sent");
        const QString onServer = sh("curl -s -X PROPFIND -H 'Depth: 1' " + base + listId.section('/', -2, -2) + "/");
        check(onServer.contains(id.section('/', -1)), "new task exists on the server");

        s.setCompleted(id, true);
        waitSync(s);
        const QString ics = sh("curl -s " + base + listId.section('/', -2, -2) + "/" + id.section('/', -1));
        check(ics.contains("STATUS:COMPLETED") && ics.contains("COMPLETED:") && ics.contains("PERCENT-COMPLETE:100"),
              "completion written as STATUS/COMPLETED/PERCENT-COMPLETE");

        // Edit a task that carries a foreign property: it must survive.
        const QVariantMap seeded = byTitle(s.tasksOf(QString(), true), "Seeded task");
        s.update(seeded.value("id").toString(), "Seeded task (edited)", "Some notes", QDate(2026, 12, 24));
        waitSync(s);
        const QString seededIcs = sh("curl -s " + base + "tasks/seeded.ics");
        check(seededIcs.contains("SUMMARY:Seeded task (edited)") && seededIcs.contains("DUE;VALUE=DATE:20261224"),
              "edit written to server");
        check(seededIcs.contains("X-APPLE-SORT-ORDER:42"), "foreign property preserved on edit");

        // Conflict: server copy changes after our last sync, then we edit locally.
        sh("curl -s -X PUT -H 'Content-Type: text/calendar' --data-binary @" + dir
           + "/../seeded-server-edit.ics " + base + "tasks/seeded.ics");
        s.update(seeded.value("id").toString(), "Local edit loses", "", QDate());
        waitSync(s);
        check(byTitle(s.tasksOf(QString(), true), "Changed on phone").value("id").isValid(),
              "conflict: server version kept");
        check(s.status().contains("server version kept"), "conflict reported in status");

        s.remove(id);
        waitSync(s);
        const QString after = sh("curl -s -o /dev/null -w '%{http_code}' " + base + listId.section('/', -2, -2) + "/"
                                 + id.section('/', -1));
        check(after == "404", "deleted on the server");

        // In the background (planner left with the home gesture): the periodic sync is
        // off, but a change made just before leaving is still sent.
        check(!s.syncDue(), "nothing due right after a sync");
        s.add(listId, "Added before leaving", QDate());
        check(s.syncDue(), "unsent change makes a sync due");
        s.setAutoSync(false);
        waitSync(s);
        check(s.pendingCount() == 0, "background: last change still sent");
    }
    {
        // Offline: unreachable server -> changes stay queued and survive a restart.
        QDir().mkpath(dir + "/../offline/cache");
        QFile::copy(dir + "/cache/tasks.json", dir + "/../offline/cache/tasks.json");
        TaskStore s(dir + "/../offline");
        const QString listId = s.lists().value(0).toMap().value("id").toString();
        check(!listId.isEmpty(), "offline store starts from cached lists");
        s.add(listId, "Offline task", QDate());
        waitSync(s);
        check(s.pendingCount() == 1 && (s.status().contains("could not") || s.status().contains("failed")),
              "offline: change kept pending, error shown");
    }
    {
        TaskStore s(dir + "/../offline");
        check(s.pendingCount() == 1, "offline queue survives restart");
    }
    {
        // Planner and launcher share cache/tasks.json: a change made by one store
        // must not be overwritten by the other.
        TaskStore planner(dir + "/../offline"), launcher(dir + "/../offline");
        const QString listId = planner.lists().value(0).toMap().value("id").toString();
        const QString a = launcher.add(listId, "Added on home screen", QDate());
        const QString b = planner.add(listId, "Added in planner", QDate());
        check(!a.isEmpty() && !b.isEmpty(), "shared file: both stores add a task");
        launcher.setCompleted(b, true);
        TaskStore fresh(dir + "/../offline");
        const QVariantList all = fresh.tasksOf(listId, true);
        check(byTitle(all, "Added on home screen").value("id").isValid()
              && byTitle(all, "Added in planner").value("completed").toBool(),
              "shared file: changes from both stores kept");
    }
    std::printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
