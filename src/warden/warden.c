/*
 * warden: starts the CoDriver RT services, watches them and restarts any
 * that dies (SCHED_FIFO 20).
 *
 * Services come from a config file, one per line, started in order; warden
 * waits for each to report ready before starting the next:
 *
 *   name[:uid] | ready marker | command line
 *   brain:1001 | brain_ready | /data/codriver/brain -m /data/models/qwen35-2b-q4_k_m.gguf
 *
 * With ":uid" the service runs as that unprivileged user. Leading NAME=value
 * words in the command line set that service's environment, as in a shell
 * (ttsd: LD_LIBRARY_PATH for the Spanish voice's onnxruntime).
 *
 * A service is ready when its log (/tmp/<name>.log, its stdout and stderr)
 * shows the marker after the latest start.
 *
 * Deaths are reported by the QNX process manager as a pulse
 * (procmgr_event_notify_add with PROCMGR_EVENT_PROCESS_DEATH), so warden
 * reacts at once instead of polling. It then reaps the child, restarts it,
 * and measures the time to recovery: from the death to the ready marker.
 * After the assistant (brain) comes back, the driver hears "Assistant
 * restarted". A service that dies 5 times within a minute is restarted only
 * every 5 s after that.
 *
 *   warden [CONFIG]     (default /data/codriver/warden.conf)
 */
#define _QNX_SOURCE
#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/procmgr.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <secpol/secpol.h>

#include "../cabaudio/arbiter.h"
#include "../ipc/codriver_ipc.h"

#define MAX_SVC 16
#define MAX_ARGS 24
#define MAX_ENV 64

extern char **environ;

typedef struct {
    char name[32];
    int uid;             /* run as this user, -1: as warden's user */
    char ready[64];
    char cmd[512];
    pid_t pid;
    off_t log_from;      /* log size when last started: look for the marker after it */
    int is_ready;
    double died_ms;      /* when it died, 0 if running since the first start */
    double started_ms;
    double deaths[5];    /* times of the last deaths, for the back-off */
    unsigned restarts;
    double hold_until;   /* back-off */
} svc_t;

static svc_t svc[MAX_SVC];
static int n_svc;

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\n' || e[-1] == '\r'))
        *--e = '\0';
    return s;
}

static int load(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;
    char line[700];
    while (fgets(line, sizeof line, f) && n_svc < MAX_SVC) {
        char *l = trim(line);
        if (!*l || *l == '#')
            continue;
        char *a = strchr(l, '|'), *b = a ? strchr(a + 1, '|') : NULL;
        if (!b)
            continue;
        *a = *b = '\0';
        svc_t *s = &svc[n_svc++];
        memset(s, 0, sizeof *s);
        snprintf(s->name, sizeof s->name, "%s", trim(l));
        s->uid = -1;
        char *colon = strchr(s->name, ':'); /* "brain:1001": run as user 1001 */
        if (colon) {
            *colon = '\0';
            s->uid = atoi(colon + 1);
        }
        snprintf(s->ready, sizeof s->ready, "%s", trim(a + 1));
        snprintf(s->cmd, sizeof s->cmd, "%s", trim(b + 1));
    }
    fclose(f);
    return n_svc;
}

static void log_path(const svc_t *s, char *out, size_t n) { snprintf(out, n, "/tmp/%s.log", s->name); }

static int start(svc_t *s)
{
    char buf[512], *argv[MAX_ARGS + 1];
    int argc = 0;
    snprintf(buf, sizeof buf, "%s", s->cmd);
    for (char *t = strtok(buf, " \t"); t && argc < MAX_ARGS; t = strtok(NULL, " \t"))
        argv[argc++] = t;
    argv[argc] = NULL;
    /* leading NAME=value words set the service's environment, as in a shell:
     * "LD_LIBRARY_PATH=/data/sherpa/lib /data/codriver/ttsd" */
    char *envp[MAX_ENV + MAX_ARGS + 1];
    int ne = 0, skip = 0;
    while (skip < argc && strchr(argv[skip], '=') && argv[skip][0] != '/' && argv[skip][0] != '=')
        skip++;
    for (char **e = environ; *e && ne < MAX_ENV; e++) {
        size_t k = strcspn(*e, "=");
        int overridden = 0;
        for (int i = 0; i < skip; i++)
            overridden |= !strncmp(argv[i], *e, k + 1);
        if (!overridden)
            envp[ne++] = *e;
    }
    for (int i = 0; i < skip; i++)
        envp[ne++] = argv[i];
    envp[ne] = NULL;
    for (int i = skip; i <= argc; i++)
        argv[i - skip] = argv[i];
    argc -= skip;
    if (!argc)
        return -1;

    char lp[64];
    log_path(s, lp, sizeof lp);
    int fd = open(lp, O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW, 0644); /* no symlink tricks in /tmp */
    struct stat st;
    s->log_from = (fd >= 0 && fstat(fd, &st) == 0) ? st.st_size : 0;

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    if (fd >= 0) {
        posix_spawn_file_actions_adddup2(&fa, fd, 1);
        posix_spawn_file_actions_adddup2(&fa, fd, 2);
    }
    /* children start with default scheduling; each sets its own policy */
    posix_spawnattr_t at;
    posix_spawnattr_init(&at);
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = 10;
    posix_spawnattr_setschedpolicy(&at, SCHED_RR);
    posix_spawnattr_setschedparam(&at, &sp);
    /* with a security policy in force, each service runs as its own type,
     * derived from warden's type and the service name (brain -> brain_t);
     * without a policy this does nothing */
    if (secpol_posix_spawnattr_settypeid(NULL, &at, s->name, 0) == -1 && errno != ENOTSUP)
        fprintf(stdout, "{\"ev\":\"type_failed\",\"name\":\"%s\",\"error\":\"%s\"}\n", s->name, strerror(errno));
    /* QNX's own spawn flags (POSIX_SPAWN_SETCRED is 0x80000) do not fit in
     * the POSIX short flags: use the extended flags, keeping any already set */
    uint32_t flags = 0;
    posix_spawnattr_getxflags(&at, &flags);
    flags |= POSIX_SPAWN_SETSCHEDULER | POSIX_SPAWN_SETSCHEDPARAM;
    if (s->uid >= 0) {
        /* an unprivileged user: it keeps only what the security policy grants */
        posix_spawnattr_setcred(&at, (uid_t)s->uid, (gid_t)s->uid);
        flags |= POSIX_SPAWN_SETCRED;
    }
    posix_spawnattr_setxflags(&at, flags);
    int rc = posix_spawn(&s->pid, argv[0], &fa, &at, argv, envp);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    if (fd >= 0)
        close(fd);
    if (rc) {
        fprintf(stdout, "{\"ev\":\"spawn_failed\",\"name\":\"%s\",\"error\":\"%s\",\"retry_ms\":5000}\n", s->name,
                strerror(rc));
        fflush(stdout);
        s->pid = 0;
        s->hold_until = now_ms() + 5000; /* do not spin on a spawn that keeps failing */
        return -1;
    }
    s->is_ready = 0;
    s->started_ms = now_ms();
    return 0;
}

/* Has the service printed its ready marker since it last started? */
static int check_ready(svc_t *s)
{
    if (s->is_ready || !s->pid)
        return s->is_ready;
    if (!s->ready[0] || !strcmp(s->ready, "-"))
        return s->is_ready = 1;
    char lp[64];
    log_path(s, lp, sizeof lp);
    FILE *f = fopen(lp, "r");
    if (!f)
        return 0;
    fseeko(f, s->log_from, SEEK_SET);
    char line[1024];
    while (fgets(line, sizeof line, f))
        if (strstr(line, s->ready)) {
            s->is_ready = 1;
            break;
        }
    fclose(f);
    return s->is_ready;
}

static void say_restarted(void)
{
    int cab = open(CAB_PATH, O_RDWR);
    if (cab < 0)
        return;
    cab_play_t r;
    memset(&r, 0, sizeof r);
    r.level = CAB_ASSIST;
    strncpy(r.clip, "assist_restarted", sizeof r.clip - 1);
    devctl(cab, CAB_DCMD_PLAY, &r, sizeof r, NULL);
    close(cab);
}

static const char *why(int status, char *b, size_t n)
{
    if (WIFSIGNALED(status))
        snprintf(b, n, "signal %d", WTERMSIG(status));
    else
        snprintf(b, n, "exit %d", WEXITSTATUS(status));
    return b;
}

static void reap(void)
{
    int status;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
        for (int i = 0; i < n_svc; i++) {
            svc_t *s = &svc[i];
            if (s->pid != pid)
                continue;
            double t = now_ms();
            char b[32];
            printf("{\"ev\":\"died\",\"name\":\"%s\",\"pid\":%d,\"why\":\"%s\",\"up_ms\":%.0f}\n", s->name, pid,
                   why(status, b, sizeof b), t - s->started_ms);
            fflush(stdout);
            s->pid = 0;
            s->is_ready = 0;
            s->died_ms = t;
            memmove(s->deaths, s->deaths + 1, sizeof s->deaths - sizeof s->deaths[0]);
            s->deaths[4] = t;
            if (s->deaths[0] > 0 && t - s->deaths[0] < 60000) {
                s->hold_until = t + 5000;
                printf("{\"ev\":\"backoff\",\"name\":\"%s\",\"ms\":5000}\n", s->name);
                fflush(stdout);
            }
        }
    }
}

int main(int argc, char **argv)
{
    const char *conf = argc > 1 ? argv[1] : "/data/codriver/warden.conf";
    if (load(conf) <= 0) {
        fprintf(stderr, "warden: no services in %s\n", conf);
        return 1;
    }
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = 20;
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);

    /* death pulses from the process manager, and a 50 ms timer for readiness */
    int chid = ChannelCreate(_NTO_CHF_PRIVATE);
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent dev;
    SIGEV_PULSE_INIT(&dev, coid, 20, PULSE_KICK, 0);
    int death_pulses = 1;
    if (MsgRegisterEvent(&dev, SYSMGR_COID) == -1 ||
        procmgr_event_notify_add(PROCMGR_EVENT_PROCESS_DEATH, &dev) == -1) {
        perror("warden: death notification (falling back to the timer)");
        death_pulses = 0;
    }
    struct sigevent tev;
    SIGEV_PULSE_INIT(&tev, coid, 20, PULSE_TICK, 0);
    timer_t tid;
    timer_create(CLOCK_MONOTONIC, &tev, &tid);
    struct itimerspec its = {{0, 50000000L}, {0, 50000000L}};
    timer_settime(tid, 0, &its, NULL);

    printf("{\"ev\":\"warden_ready\",\"services\":%d,\"death_pulses\":%s,\"prio\":20}\n", n_svc,
           death_pulses ? "true" : "false");
    fflush(stdout);

    /* start in order, each once the one before is ready */
    int next = 0;
    double next_started = 0;
    for (;;) {
        if (next < n_svc && (next == 0 || svc[next - 1].is_ready || now_ms() - next_started > 60000)) {
            start(&svc[next]);
            printf("{\"ev\":\"started\",\"name\":\"%s\",\"pid\":%d}\n", svc[next].name, svc[next].pid);
            fflush(stdout);
            next_started = now_ms();
            next++;
        }

        struct _pulse p;
        if (MsgReceivePulse(chid, &p, sizeof p, NULL) == -1)
            continue;
        if (p.code == PULSE_KICK || !death_pulses)
            reap();

        double t = now_ms();
        for (int i = 0; i < next; i++) {
            svc_t *s = &svc[i];
            if (!s->pid && t >= s->hold_until) {
                if (start(s) == 0) {
                    s->restarts++;
                    printf("{\"ev\":\"restarted\",\"name\":\"%s\",\"pid\":%d,\"after_ms\":%.0f}\n", s->name,
                           s->pid, t - s->died_ms);
                    fflush(stdout);
                }
            }
            int was = s->is_ready;
            if (!was && check_ready(s)) {
                if (s->died_ms > 0) {
                    printf("{\"ev\":\"recovered\",\"name\":\"%s\",\"mttr_ms\":%.0f,\"restarts\":%u}\n", s->name,
                           now_ms() - s->died_ms, s->restarts);
                    if (!strcmp(s->name, "brain"))
                        say_restarted();
                    s->died_ms = 0;
                } else {
                    printf("{\"ev\":\"ready\",\"name\":\"%s\",\"start_ms\":%.0f}\n", s->name, now_ms() - s->started_ms);
                }
                fflush(stdout);
            }
        }
    }
}
