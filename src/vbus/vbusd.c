/*
 * vbusd: the vehicle bus service on QNX.
 *
 * A receive thread takes the drive simulator's J1939 frames from UDP (on a
 * truck: the CAN driver), stamps each with its arrival time and merges it
 * into the vehicle state. A resource manager publishes the state at
 * /dev/vehicle:
 *
 *   devctl VBUS_DCMD_GET_STATE   a copy of vstate_t
 *   devctl VBUS_DCMD_NOTIFY      register a pulse, delivered after every frame
 *   devctl VBUS_DCMD_SEND_CAN    transmit a frame: only for types the security
 *                                policy grants "vehicle send" (no assistant type)
 *   read                         one line of text (cat /dev/vehicle)
 *   write                        refused: nothing writes to the vehicle
 *
 *   vbusd [-p PORT]      (default 47100)
 */
#define _QNX_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/neutrino.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <secpol/secpol.h>

#include "../hos/hos.h"
#include "../ipc/codriver_ipc.h"
#include "j1939.h"
#include "vstate.h"

#define MAX_SUBS 16

typedef struct {
    int used;
    rcvid_t rcvid;
    struct sigevent ev;
    const void *ocb;
} sub_t;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER; /* priority inheritance by default */
static vstate_t state;
static sub_t subs[MAX_SUBS];
static unsigned long n_bad, n_gaps, n_pulses, n_tx_ok, n_tx_refused;
static secpol_permission_t *perm_send; /* custom permission: vehicle send */

static uint64_t mono_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void set_fifo(int prio)
{
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = cd_prio(prio);
    int rc = pthread_setschedparam(pthread_self(), cd_policy(SCHED_FIFO), &sp);
    if (rc)
        fprintf(stderr, "vbusd: SCHED_FIFO %d failed: %s\n", prio, strerror(rc));
}

/* ---- receive thread ---------------------------------------------------- */

static int udp_port = 47100;

static void *rx_thread(void *arg)
{
    (void)arg;
    set_fifo(PRIO_VBUSD);
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)udp_port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof a) < 0) {
        perror("vbusd: udp");
        exit(1);
    }
    uint32_t next_seq = 0;
    int64_t t0_us = 0;
    for (;;) {
        uint8_t buf[VBUS_MAX_PKT];
        ssize_t n = recv(fd, buf, sizeof buf, 0);
        uint64_t rx = mono_ns();
        if (n < 0)
            continue;
        vbus_pkt_t p;
        if (vbus_pkt_decode(buf, (size_t)n, &p) != 0) {
            n_bad++;
            continue;
        }
        if (p.seq != 0 && p.seq != next_seq)
            n_gaps++;
        next_seq = p.seq + 1;
        if (p.seq == 0)
            t0_us = 0;
        if (p.type == VBUS_PKT_CAN && t0_us == 0)
            t0_us = p.t_us; /* scenario time 0 is the first vehicle frame */
        if (p.type == VBUS_PKT_MARK) {
            printf("{\"ev\":\"mark\",\"t_sim\":%.2f,\"text\":\"%s\"}\n",
                   (double)(p.t_us - t0_us) / 1e6, p.text);
            fflush(stdout);
        }

        sub_t snap[MAX_SUBS];
        pthread_mutex_lock(&lock);
        int changed = vstate_apply(&state, &p, rx);
        if (changed)
            memcpy(snap, subs, sizeof snap);
        pthread_mutex_unlock(&lock);
        if (!changed)
            continue;
        for (int i = 0; i < MAX_SUBS; i++) {
            if (!snap[i].used)
                continue;
            if (MsgDeliverEvent(snap[i].rcvid, &snap[i].ev) == -1 && errno == ESRCH) {
                pthread_mutex_lock(&lock);
                if (subs[i].used && subs[i].rcvid == snap[i].rcvid)
                    subs[i].used = 0;
                pthread_mutex_unlock(&lock);
            } else {
                n_pulses++;
            }
        }
    }
    return NULL;
}

/* ---- resource manager -------------------------------------------------- */

static resmgr_connect_funcs_t cfuncs;
static resmgr_io_funcs_t iofuncs;
static iofunc_attr_t attr;

static int format_state(char *b, size_t cap)
{
    vstate_t v;
    pthread_mutex_lock(&lock);
    v = state;
    pthread_mutex_unlock(&lock);
    double ttc = vstate_ttc(&v);
    char lead[48] = "none", t[16] = "-";
    if (v.lead_valid)
        snprintf(lead, sizeof lead, "%.0f m at %.0f km/h", v.lead_m, v.lead_kmh);
    if (ttc >= 0)
        snprintf(t, sizeof t, "%.1f s", ttc);
    return snprintf(b, cap,
                    "speed %.1f km/h  rpm %.0f  brake %.1f%%  accel %.2f m/s2  lead %s  ttc %s  "
                    "duty %s  frames %u  bad %lu  gaps %lu\n",
                    v.speed_kmh, v.engine_rpm, v.brake_pct, v.accel_mps2, lead, t,
                    hos_status_name((hos_status_t)v.duty), v.frames, n_bad, n_gaps);
}

static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    int st = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (st != EOK)
        return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;
    char b[512];
    int n = format_state(b, sizeof b);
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

static int io_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb)
{
    (void)ctp; (void)msg; (void)ocb;
    return EROFS; /* the vehicle bus is read-only to every client */
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, RESMGR_OCB_T *ocb)
{
    int st = iofunc_devctl_default(ctp, msg, ocb);
    if (st != (int)_RESMGR_DEFAULT)
        return st;

    switch (msg->i.dcmd) {
    case VBUS_DCMD_GET_STATE: {
        vstate_t v;
        pthread_mutex_lock(&lock);
        v = state;
        pthread_mutex_unlock(&lock);
        memset(&msg->o, 0, sizeof msg->o);
        memcpy(_DEVCTL_DATA(msg->o), &v, sizeof v);
        msg->o.nbytes = sizeof v;
        return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o + sizeof v);
    }
    case VBUS_DCMD_NOTIFY: {
        if (msg->i.nbytes < sizeof(struct sigevent))
            return EINVAL;
        struct sigevent ev;
        memcpy(&ev, _DEVCTL_DATA(msg->i), sizeof ev);
        int slot = -1;
        pthread_mutex_lock(&lock);
        for (int i = 0; i < MAX_SUBS && slot < 0; i++)
            if (!subs[i].used)
                slot = i;
        if (slot >= 0) {
            subs[slot].used = 1;
            subs[slot].rcvid = ctp->rcvid;
            subs[slot].ev = ev;
            subs[slot].ocb = ocb;
        }
        pthread_mutex_unlock(&lock);
        if (slot < 0)
            return EAGAIN;
        memset(&msg->o, 0, sizeof msg->o);
        return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o);
    }
    case VBUS_DCMD_SEND_CAN: {
        if (msg->i.nbytes < sizeof(vbus_can_tx_t))
            return EINVAL;
        vbus_can_tx_t tx;
        memcpy(&tx, _DEVCTL_DATA(msg->i), sizeof tx);
        /* the security policy decides who may put frames on the bus */
        if (!perm_send || secpol_check_permission(&ctp->info, secpol_type_id(), perm_send) != 0) {
            n_tx_refused++;
            printf("{\"ev\":\"can_tx_refused\",\"pid\":%d,\"can_id\":\"%08X\",\"refused\":%lu}\n",
                   ctp->info.pid, tx.can_id, n_tx_refused);
            fflush(stdout);
            return EPERM;
        }
        n_tx_ok++;
        /* the VM has no CAN controller: an allowed frame is only logged */
        printf("{\"ev\":\"can_tx\",\"pid\":%d,\"can_id\":\"%08X\",\"allowed\":%lu}\n", ctp->info.pid, tx.can_id,
               n_tx_ok);
        fflush(stdout);
        memset(&msg->o, 0, sizeof msg->o);
        return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o);
    }
    default:
        return ENOSYS;
    }
}

static int io_close_ocb(resmgr_context_t *ctp, void *reserved, RESMGR_OCB_T *ocb)
{
    pthread_mutex_lock(&lock);
    for (int i = 0; i < MAX_SUBS; i++)
        if (subs[i].used && subs[i].ocb == ocb)
            subs[i].used = 0;
    pthread_mutex_unlock(&lock);
    return iofunc_close_ocb_default(ctp, reserved, ocb);
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-p") && i + 1 < argc) {
            udp_port = atoi(argv[++i]);
        } else {
            fprintf(stderr, "usage: %s [-p PORT]\n", argv[0]);
            return 2;
        }
    }
    set_fifo(PRIO_VBUSD);
    perm_send = secpol_get_permission(NULL, "vehicle", "send", 0);

    dispatch_t *dpp = dispatch_create();
    if (!dpp) {
        perror("vbusd: dispatch_create");
        return 1;
    }
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cfuncs, _RESMGR_IO_NFUNCS, &iofuncs);
    iofuncs.read = io_read;
    iofuncs.write = io_write;
    iofuncs.devctl = io_devctl;
    iofuncs.close_ocb = io_close_ocb;
    iofunc_attr_init(&attr, S_IFCHR | 0444, NULL, NULL);

    resmgr_attr_t ra;
    memset(&ra, 0, sizeof ra);
    ra.nparts_max = 1;
    ra.msg_max_size = 2048;
    if (resmgr_attach(dpp, &ra, VBUS_PATH, _FTYPE_ANY, 0, &cfuncs, &iofuncs, &attr) == -1) {
        perror("vbusd: resmgr_attach " VBUS_PATH);
        return 1;
    }

    pthread_t th;
    pthread_create(&th, NULL, rx_thread, NULL);
    uint32_t pid_ = 0;
    int pol = secpol_get_policy_id(&pid_) == 0 && pid_ != SECPOL_POLICY_ID_NO_POLICY;
    printf("{\"ev\":\"vbusd_ready\",\"path\":\"%s\",\"udp\":%d,\"prio\":%d,\"secpol\":%s,\"type\":%s}\n",
           VBUS_PATH, udp_port, PRIO_VBUSD, pol ? "true" : "false",
           pol && secpol_get_type_name(NULL, secpol_type_id()) ? "\"set\"" : "null");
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
