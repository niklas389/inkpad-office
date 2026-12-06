#include "diag.h"

#include <cerrno>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <sys/time.h>
#include <unistd.h>

static void stamp(FILE *out)
{
    timeval tv;
    gettimeofday(&tv, nullptr);
    tm t;
    localtime_r(&tv.tv_sec, &t);
    char buf[32];
    strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%S", &t);
    fprintf(out, "%s.%03ld ", buf, long(tv.tv_usec / 1000));
}

void diagProcs(FILE *out, const char *tag)
{
    DIR *d = opendir("/proc");
    if (!d)
        return;
    stamp(out);
    fprintf(out, "procs (%s):\n", tag);
    while (dirent *e = readdir(d)) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9')
            continue;
        char path[64], cmd[256];
        snprintf(path, sizeof path, "/proc/%s/cmdline", e->d_name);
        const int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            continue;
        const ssize_t n = read(fd, cmd, sizeof cmd - 1);
        close(fd);
        if (n <= 0)
            continue;
        for (ssize_t i = 0; i < n; ++i)
            if (cmd[i] == 0)
                cmd[i] = ' ';
        cmd[n] = 0;
        if (strstr(cmd, ".app"))
            fprintf(out, "    %s %s\n", e->d_name, cmd);
    }
    closedir(d);
    fflush(out);
}

int diagDrainKmsg(int fd, FILE *out)
{
    int requests = 0;
    char buf[1024];
    for (;;) {
        const ssize_t n = read(fd, buf, sizeof buf - 1);
        if (n <= 0) {
            if (n < 0 && errno == EPIPE)
                continue;   // records overwritten; the next read gets the following one
            break;
        }
        buf[n] = 0;
        if (strstr(buf, "EVT_POINTER") || strstr(buf, "w2q:") || strstr(buf, "SYNC\n"))
            continue;
        const char *msg = strchr(buf, ';');
        msg = msg ? msg + 1 : buf;
        // Userspace records (monitor and apps log as "U[pid]") plus anything about tasks.
        if (!strstr(msg, "U[") && !strstr(msg, "task") && !strstr(msg, "taskmgr"))
            continue;
        if (strstr(msg, "ev=149"))
            ++requests;
        stamp(out);
        fprintf(out, "kmsg: %s", msg);
        if (msg[strlen(msg) - 1] != '\n')
            fputc('\n', out);
    }
    fflush(out);
    return requests;
}

void diagForkLogger(const char *path, int seconds)
{
    if (fork() != 0)
        return;   // parent (or fork failure): carry on
    // Child: detach from the parent's output and log on its own.
    setsid();
    FILE *out = fopen(path, "w");
    if (!out)
        _exit(0);
    const int kmsg = open("/dev/kmsg", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (kmsg < 0)
        fprintf(out, "kmsg: cannot open: %s\n", strerror(errno));
    for (int t = 0; t <= seconds; ++t) {
        if (t == 3 || t == 15 || t == 60 || t == seconds)
            diagProcs(out, "stock home");
        int req = 0;
        if (kmsg >= 0)
            req = diagDrainKmsg(kmsg, out);
        if (req > 0)
            diagProcs(out, "after home gesture");
        sleep(1);
    }
    fclose(out);
    _exit(0);
}
