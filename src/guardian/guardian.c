/*
 * guardian: the safety monitor on QNX, the highest-priority CoDriver RT
 * process (SCHED_FIFO 50).
 *
 * It wakes on a pulse from vbusd after every vehicle frame, and on its own
 * 10 ms timer as a watchdog (stale data is detected even when no frame
 * arrives). Each wake-up reads the vehicle state from /dev/vehicle and runs
 * the hazard rules (hazard.c). A forward collision warning goes straight to
 * cabaudio as a SAFETY clip, with the arrival time of the vehicle frame that
 * caused it, so cabaudio can measure the whole path.
 *
 * guardian never runs inference, never touches the disk after start-up and
 * only sends small fixed-size messages, so its worst case is short and
 * bounded.
 *
 *   guardian [-n] [-r REARM_S]
 *     -n  log only, do not request audio
 *     -r  re-arm the forward collision warning after REARM_S (default 3 s;
 *         the latency harness uses 0 to raise thousands of alerts)
 */
#define _QNX_SOURCE
#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <time.h>
#include <unistd.h>

#include "../cabaudio/arbiter.h"
#include "../ipc/codriver_ipc.h"
#include "hazard.h"

static uint64_t mono_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* What the query thread reports; written by the safety thread. The mutex
 * uses priority inheritance (the QNX default), so the low-priority reader
 * can never hold up the safety thread for long. */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static guardian_state_t pub = {0, 0, 0, 0, -1};

static void *query_server(void *arg)
{
    (void)arg;
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = cd_prio(10);
    pthread_setschedparam(pthread_self(), cd_policy(SCHED_FIFO), &sp);
    name_attach_t *att = name_attach(NULL, GUARDIAN_NAME, 0);
    if (!att) {
        perror("guardian: name_attach");
        return NULL;
    }
    for (;;) {
        union {
            struct _pulse pulse;
            uint16_t type;
            guardian_msg_t m;
            char raw[64];
        } msg;
        rcvid_t rcvid = MsgReceive(att->chid, &msg, sizeof msg, NULL);
        if (rcvid == -1)
            continue;
        if (rcvid == 0) { /* a client went away */
            if (msg.pulse.code == _PULSE_CODE_DISCONNECT)
                ConnectDetach(msg.pulse.scoid);
            continue;
        }
        if (msg.type == _IO_CONNECT) { /* name_open() */
            MsgReply(rcvid, EOK, NULL, 0);
            continue;
        }
        if (msg.type != GUARDIAN_MSG_GET) {
            MsgError(rcvid, ENOSYS);
            continue;
        }
        guardian_state_t s;
        pthread_mutex_lock(&lock);
        s = pub;
        pthread_mutex_unlock(&lock);
        MsgReply(rcvid, EOK, &s, sizeof s);
    }
    return NULL;
}

static int open_retry(const char *path, int flags)
{
    for (int i = 0; i < 100; i++) {
        int fd = open(path, flags);
        if (fd >= 0)
            return fd;
        struct timespec ts = {0, 100000000L};
        nanosleep(&ts, NULL);
    }
    fprintf(stderr, "guardian: cannot open %s: %s\n", path, strerror(errno));
    return -1;
}

/* A connection to a server that died (and was restarted by warden) stays
 * dead: devctl fails with EBADF or ESRCH. Reconnect and retry once. */
static int dead_conn(int rc) { return rc == EBADF || rc == ESRCH; }

static void request(int *cab, int level, const char *clip, uint64_t t_event)
{
    if (*cab < 0)
        return;
    cab_play_t r;
    memset(&r, 0, sizeof r);
    r.level = level;
    r.t_event_ns = t_event;
    strncpy(r.clip, clip, sizeof r.clip - 1);
    int rc = devctl(*cab, CAB_DCMD_PLAY, &r, sizeof r, NULL);
    if (dead_conn(rc)) {
        close(*cab);
        *cab = open(CAB_PATH, O_RDWR);
        rc = *cab < 0 ? errno : devctl(*cab, CAB_DCMD_PLAY, &r, sizeof r, NULL);
        printf("{\"ev\":\"cab_reconnect\",\"ok\":%s}\n", rc == EOK ? "true" : "false");
    }
    if (rc != EOK)
        fprintf(stderr, "guardian: play %s: %s\n", clip, strerror(rc));
}

int main(int argc, char **argv)
{
    int log_only = 0;
    double rearm_s = -1;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-n"))
            log_only = 1;
        else if (!strcmp(argv[i], "-r") && i + 1 < argc)
            rearm_s = atof(argv[++i]); /* latency harness: re-arm after this many seconds */
    }

    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = cd_prio(PRIO_GUARDIAN);
    int rc = pthread_setschedparam(pthread_self(), cd_policy(SCHED_FIFO), &sp);
    if (rc)
        fprintf(stderr, "guardian: SCHED_FIFO %d failed: %s\n", PRIO_GUARDIAN, strerror(rc));

    int vfd = open_retry(VBUS_PATH, O_RDONLY);
    if (vfd < 0)
        return 1;
    int cab = log_only ? -1 : open_retry(CAB_PATH, O_RDWR);

    int chid = ChannelCreate(_NTO_CHF_PRIVATE);
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);

    /* vbusd pulses us after every frame; QNX 8 wants server-delivered
     * events registered with the kernel against that server connection */
    struct sigevent vev;
    SIGEV_PULSE_INIT(&vev, coid, cd_prio(PRIO_GUARDIAN), PULSE_VBUS, 0);
    if (MsgRegisterEvent(&vev, vfd) == -1)
        perror("guardian: MsgRegisterEvent");
    rc = devctl(vfd, VBUS_DCMD_NOTIFY, &vev, sizeof vev, NULL);
    if (rc != EOK) {
        fprintf(stderr, "guardian: notify: %s\n", strerror(rc));
        return 1;
    }

    /* 10 ms watchdog tick */
    struct sigevent tev;
    SIGEV_PULSE_INIT(&tev, coid, cd_prio(PRIO_GUARDIAN), PULSE_TICK, 0);
    timer_t tid;
    if (timer_create(CLOCK_MONOTONIC, &tev, &tid) == -1) {
        perror("guardian: timer_create");
        return 1;
    }
    struct itimerspec its;
    its.it_value.tv_sec = 0;
    its.it_value.tv_nsec = 10000000L;
    its.it_interval = its.it_value;
    timer_settime(tid, 0, &its, NULL);

    if (mlockall(MCL_CURRENT | MCL_FUTURE) == -1)
        perror("guardian: mlockall");

    hz_t hz;
    hz_params_t hp = hz_default_params();
    if (rearm_s >= 0)
        hp.rearm_s = rearm_s;
    hz_init(&hz, hp);
    pthread_t qth;
    pthread_create(&qth, NULL, query_server, NULL);
    printf("{\"ev\":\"guardian_ready\",\"prio\":%d,\"tick_ms\":10,\"ttc_on\":%.1f,\"audio\":%s}\n",
           PRIO_GUARDIAN, hz.p.ttc_on, cab >= 0 ? "true" : "false");
    fflush(stdout);

    unsigned long wakes = 0;
    for (;;) {
        struct _pulse p;
        if (MsgReceivePulse(chid, &p, sizeof p, NULL) == -1)
            continue;
        if (p.code != PULSE_VBUS && p.code != PULSE_TICK)
            continue;
        wakes++;
        vstate_t v;
        int vrc = devctl(vfd, VBUS_DCMD_GET_STATE, &v, sizeof v, NULL);
        if (dead_conn(vrc)) {
            /* vbusd died: our connection and its pulse registration are gone.
             * Exit so warden restarts guardian, which reconnects in ms. */
            printf("{\"ev\":\"vbus_lost\",\"error\":\"%s\"}\n", strerror(vrc));
            fflush(stdout);
            return 3;
        }
        if (vrc != EOK)
            continue;
        uint64_t now = mono_ns();
        int e = hz_step(&hz, &v, now);
        if (!e)
            continue;
        pthread_mutex_lock(&lock);
        pub.workload = hz.workload;
        pub.fcw = hz.fcw;
        pub.stale = hz.stale;
        pub.n_fcw = hz.n_fcw;
        pub.ttc = hz.ttc;
        pthread_mutex_unlock(&lock);

        if (e & HZ_FCW_ON) {
            request(&cab, CAB_SAFETY, "fcw", v.rx_ns);
            uint64_t done = mono_ns();
            printf("{\"ev\":\"fcw\",\"t_sim\":%.2f,\"ttc\":%.2f,\"speed\":%.1f,\"lead_m\":%.1f,\"lead_kmh\":%.1f,"
                   "\"decide_us\":%.1f,\"request_us\":%.1f}\n",
                   (v.sim_t_us - v.t0_us) / 1e6, hz.ttc, v.speed_kmh, v.lead_m, v.lead_kmh,
                   (now - v.rx_ns) / 1e3,
                   (done - v.rx_ns) / 1e3);
        }
        if (e & HZ_FCW_OFF)
            printf("{\"ev\":\"fcw_clear\",\"t_sim\":%.2f,\"ttc\":%.2f}\n",
                   (v.sim_t_us - v.t0_us) / 1e6, hz.ttc);
        if (e & HZ_WORKLOAD_HIGH)
            printf("{\"ev\":\"workload\",\"level\":\"high\"}\n");
        if (e & HZ_WORKLOAD_LOW)
            printf("{\"ev\":\"workload\",\"level\":\"low\"}\n");
        if (e & HZ_STALE_ON)
            printf("{\"ev\":\"vehicle_data\",\"state\":\"stale\"}\n");
        if (e & HZ_STALE_OFF)
            printf("{\"ev\":\"vehicle_data\",\"state\":\"ok\"}\n");
        fflush(stdout);
    }
}
