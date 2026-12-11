/*
 * hosd: hours-of-service clocks on QNX (SCHED_FIFO 30).
 *
 * Once a second it reads the vehicle state from vbusd. New duty status
 * changes are appended to a hash-chained duty log (dutylog.c: editing,
 * deleting or reordering a record breaks the chain), and the clocks are
 * recomputed with the HOS engine (hos.c: 11-hour, 14-hour, 30-minute
 * break, 60/70-hour cycle) at the scenario clock.
 *
 * The numbers the assistant says about driving time come from here, never
 * from the language model. hosd also raises the compliance warnings itself,
 * through cabaudio at COMPLIANCE level, when the driving time left crosses
 * 30 minutes and when it runs out.
 *
 * Resource manager at /dev/hos:
 *   devctl HOS_DCMD_GET   hos_report_t
 *   read                  the clocks as text (cat /dev/hos)
 *
 *   hosd [-l LOGFILE]     (default /data/codriver/duty.log, rewritten at start)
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
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/neutrino.h>
#include <time.h>
#include <unistd.h>

#include "../cabaudio/arbiter.h"
#include "../dutylog/dutylog.h"
#include "../ipc/codriver_ipc.h"
#include "hos.h"

#define MAX_LOG 256

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static dutylog_record_t dlog[MAX_LOG];
static size_t n_log;
static hos_report_t report;
static const hos_rules_t rules = {HOS_CYCLE_70_8, -5 * HOS_HOUR}; /* home terminal: US Eastern */
static FILE *logf;

static void set_fifo(int prio)
{
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = cd_prio(prio);
    pthread_setschedparam(pthread_self(), cd_policy(SCHED_FIFO), &sp);
}

static void hex(const uint8_t *h, char *out)
{
    for (int i = 0; i < SHA256_LEN; i++)
        sprintf(out + 2 * i, "%02x", h[i]);
}

/* Appends one duty change to the chained log (memory and file). */
static void append(int64_t t, hos_status_t st)
{
    if (n_log == MAX_LOG)
        return;
    hos_event_t ev = {t, st};
    dutylog_append(n_log ? &dlog[n_log - 1] : NULL, ev, &dlog[n_log]);
    if (logf) {
        char ph[2 * SHA256_LEN + 1], hh[2 * SHA256_LEN + 1];
        hex(dlog[n_log].prev, ph);
        hex(dlog[n_log].hash, hh);
        fprintf(logf, "%llu %lld %s prev=%.16s hash=%.16s\n", (unsigned long long)dlog[n_log].seq,
                (long long)t, hos_status_name(st), ph, hh);
        fflush(logf);
    }
    n_log++;
}

static void request(int *cab, const char *clip)
{
    if (*cab < 0)
        *cab = open(CAB_PATH, O_RDWR); /* cabaudio was not up yet */
    if (*cab < 0)
        return;
    cab_play_t r;
    memset(&r, 0, sizeof r);
    r.level = CAB_COMPLIANCE;
    strncpy(r.clip, clip, sizeof r.clip - 1);
    int rc = devctl(*cab, CAB_DCMD_PLAY, &r, sizeof r, NULL);
    if (rc == EBADF || rc == ESRCH) { /* cabaudio restarted: reconnect, retry once */
        close(*cab);
        *cab = open(CAB_PATH, O_RDWR);
        if (*cab >= 0)
            devctl(*cab, CAB_DCMD_PLAY, &r, sizeof r, NULL);
    }
}

static char *hm(int64_t s, char *b)
{
    if (s < 0) {
        sprintf(b, "-%lld:%02lld", (long long)(-s / 3600), (long long)(-s % 3600 / 60));
    } else {
        sprintf(b, "%lld:%02lld", (long long)(s / 3600), (long long)(s % 3600 / 60));
    }
    return b;
}

static void *monitor(void *arg)
{
    (void)arg;
    set_fifo(PRIO_HOSD);
    int vfd = -1, cab = -1;
    for (int i = 0; i < 100 && vfd < 0; i++) {
        vfd = open(VBUS_PATH, O_RDONLY);
        if (vfd < 0) {
            struct timespec ts = {0, 100000000L};
            nanosleep(&ts, NULL);
        }
    }
    if (vfd < 0) {
        fprintf(stderr, "hosd: cannot open %s\n", VBUS_PATH);
        exit(1);
    }
    cab = open(CAB_PATH, O_RDWR);

    uint32_t seen = 0;
    int64_t prev_left = -1;
    int warned30 = 0, warned0 = 0;
    for (;;) {
        struct timespec ts = {0, 250000000L};
        nanosleep(&ts, NULL);
        static vstate_t v;
        if (devctl(vfd, VBUS_DCMD_GET_STATE, &v, sizeof v, NULL) != EOK || v.duty_changes == 0)
            continue;

        pthread_mutex_lock(&lock);
        if (v.duty_changes < seen) { /* simulator restarted: new log */
            n_log = 0;
            seen = 0;
            prev_left = -1;
            warned30 = warned0 = 0;
            if (logf)
                fprintf(logf, "# restart\n");
        }
        if (v.duty_changes > seen) {
            uint32_t fresh = v.duty_changes - seen;
            if (fresh > v.n_duty_log)
                fresh = v.n_duty_log; /* older ones scrolled out of vbusd's window */
            for (uint32_t i = v.n_duty_log - fresh; i < v.n_duty_log; i++)
                append(v.duty_log[i].t_us / 1000000, (hos_status_t)v.duty_log[i].duty);
            seen = v.duty_changes;
            printf("{\"ev\":\"duty\",\"status\":\"%s\",\"log\":%zu}\n",
                   hos_status_name((hos_status_t)v.duty), n_log);
            fflush(stdout);
        }
        hos_event_t evs[MAX_LOG];
        for (size_t i = 0; i < n_log; i++)
            evs[i] = dlog[i].event;
        int64_t now = v.sim_t_us / 1000000;
        hos_clocks_t c;
        int rc = hos_compute(evs, n_log, now, &rules, &c);
        if (rc == HOS_OK) {
            report.clocks = c;
            report.now = now;
            report.duty = v.duty;
            report.log_len = (uint32_t)n_log;
            report.chain_ok = dutylog_verify(dlog, n_log) == n_log;
            report.valid = 1;
        }
        pthread_mutex_unlock(&lock);
        if (rc != HOS_OK)
            continue;

        /* compliance warnings, once each, while driving */
        int64_t left = c.can_drive;
        if (v.duty == HOS_DRIVING) {
            if (!warned30 && prev_left > 30 * 60 && left <= 30 * 60 && left > 0) {
                warned30 = 1;
                request(&cab, "hos_30");
                printf("{\"ev\":\"hos_warning\",\"clip\":\"hos_30\",\"can_drive_s\":%lld}\n", (long long)left);
                fflush(stdout);
            }
            if (!warned0 && prev_left > 0 && left <= 0) {
                warned0 = 1;
                request(&cab, "hos_break");
                printf("{\"ev\":\"hos_warning\",\"clip\":\"hos_break\",\"until_break_s\":%lld}\n",
                       (long long)c.until_break);
                fflush(stdout);
            }
        }
        if (left > 30 * 60)
            warned30 = 0;
        if (left > 0)
            warned0 = 0;
        prev_left = left;
    }
    return NULL;
}

/* ---- resource manager -------------------------------------------------- */

static resmgr_connect_funcs_t cfuncs;
static resmgr_io_funcs_t iofuncs;
static iofunc_attr_t attr;

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, RESMGR_OCB_T *ocb)
{
    int st = iofunc_devctl_default(ctp, msg, ocb);
    if (st != (int)_RESMGR_DEFAULT)
        return st;
    if (msg->i.dcmd != HOS_DCMD_GET)
        return ENOSYS;
    hos_report_t r;
    pthread_mutex_lock(&lock);
    r = report;
    pthread_mutex_unlock(&lock);
    memset(&msg->o, 0, sizeof msg->o);
    memcpy(_DEVCTL_DATA(msg->o), &r, sizeof r);
    msg->o.nbytes = sizeof r;
    return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o + sizeof r);
}

static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    int st = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (st != EOK)
        return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;
    hos_report_t r;
    pthread_mutex_lock(&lock);
    r = report;
    pthread_mutex_unlock(&lock);
    char b[400], a[5][24];
    int n;
    if (!r.valid)
        n = snprintf(b, sizeof b, "no duty records yet\n");
    else
        n = snprintf(b, sizeof b,
                     "duty %s  can drive %s  (driving %s, window %s, break in %s, cycle %s)  "
                     "log %u records, chain %s\n",
                     hos_status_name((hos_status_t)r.duty), hm(r.clocks.can_drive, a[0]),
                     hm(r.clocks.drive_left, a[1]), hm(r.clocks.window_left, a[2]),
                     hm(r.clocks.until_break, a[3]), hm(r.clocks.cycle_left, a[4]), r.log_len,
                     r.chain_ok ? "intact" : "BROKEN");
    if (n < 0)
        n = 0;
    if ((size_t)n >= sizeof b)
        n = (int)sizeof b - 1;
    size_t off = (size_t)((iofunc_ocb_t *)ocb)->offset, nb = 0;
    if (off < (size_t)n) {
        nb = (size_t)n - off;
        if (nb > msg->i.nbytes)
            nb = msg->i.nbytes;
    }
    ((iofunc_ocb_t *)ocb)->offset += nb;
    MsgReply(ctp->rcvid, (long)nb, b + off, nb);
    return _RESMGR_NOREPLY;
}

int main(int argc, char **argv)
{
    const char *path = "/data/codriver/duty.log";
    if (argc == 3 && !strcmp(argv[1], "-l"))
        path = argv[2];
    else if (argc != 1) {
        fprintf(stderr, "usage: %s [-l LOGFILE]\n", argv[0]);
        return 2;
    }
    logf = fopen(path, "w");
    set_fifo(PRIO_HOSD);

    dispatch_t *dpp = dispatch_create();
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cfuncs, _RESMGR_IO_NFUNCS, &iofuncs);
    iofuncs.read = io_read;
    iofuncs.devctl = io_devctl;
    iofunc_attr_init(&attr, S_IFCHR | 0444, NULL, NULL);
    resmgr_attr_t ra;
    memset(&ra, 0, sizeof ra);
    ra.nparts_max = 1;
    ra.msg_max_size = 2048;
    if (!dpp || resmgr_attach(dpp, &ra, HOS_PATH, _FTYPE_ANY, 0, &cfuncs, &iofuncs, &attr) == -1) {
        perror("hosd: resmgr_attach " HOS_PATH);
        return 1;
    }
    pthread_t th;
    pthread_create(&th, NULL, monitor, NULL);
    printf("{\"ev\":\"hosd_ready\",\"path\":\"%s\",\"cycle\":\"70/8\",\"prio\":%d}\n", HOS_PATH,
           PRIO_HOSD);
    fflush(stdout);

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    for (;;) {
        dispatch_context_t *c = dispatch_block(ctp);
        if (c) {
            ctp = c;
            dispatch_handler(ctp);
        }
    }
}
