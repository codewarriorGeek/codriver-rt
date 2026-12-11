/*
 * cabaudio: the cab speaker on QNX, shared by safety alerts, hours-of-service
 * warnings and the assistant.
 *
 * Pre-rendered clips (alerts, warnings, fixed phrases) are loaded from a
 * directory at start-up and locked in RAM, so no inference and no disk
 * access sits on the alert path. A playback thread at priority 45 sends one
 * 20 ms chunk per timer pulse as a continuous stream (silence when idle) to
 * the speaker: in the VM demo that is UDP to the host, in the voice-out
 * packet format (src/audio/pcm_wire.h).
 *
 * The arbiter (arbiter.c) always plays the highest level queued. A SAFETY
 * request also sends a pulse that wakes the playback thread at once, so the
 * alert does not wait for the next 20 ms tick and the assistant is cut off
 * mid-word.
 *
 * Resource manager at /dev/cabaudio:
 *   devctl CAB_DCMD_PLAY     queue a clip by name at a level
 *   devctl CAB_DCMD_FLUSH    drop a level's queue
 *   devctl CAB_DCMD_STATUS   counters and alert latency
 *   write                    raw PCM (24 kHz mono 16-bit) at ASSIST level
 *   read                     the counters as text
 *
 * Latency is measured from the cause (t_event_ns from guardian: when vbusd
 * received the vehicle frame) to the moment the first alert packet is sent.
 *
 *   cabaudio [-a DIR] [-d HOST:PORT] [-n]
 *     -a  clip directory (default /data/codriver/alerts)
 *     -d  speaker address (default 10.0.2.2:47200)
 *     -n  no network output (latency harness): everything else unchanged
 */
#define _QNX_SOURCE
#include <arpa/inet.h>
#include <dirent.h>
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
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "../audio/pcm_wire.h"
#include "../audio/wav.h"
#include "../ipc/codriver_ipc.h"
#include "arbiter.h"

#define MAX_CLIPS 64
#define TICK_NS (1000000000ull * CAB_CHUNK / CAB_RATE)

typedef struct {
    char name[32];
    int16_t *pcm;
    size_t n;
} clip_t;

static clip_t clips[MAX_CLIPS];
static int n_clips;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static cab_arb_t arb;
static cab_status_t stat_;
static int kick_coid = -1;

static int net_fd = -1;
static struct sockaddr_in speaker;
static int no_net;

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
        fprintf(stderr, "cabaudio: SCHED_FIFO %d failed: %s\n", prio, strerror(rc));
}

static const clip_t *find_clip(const char *name)
{
    for (int i = 0; i < n_clips; i++)
        if (!strcmp(clips[i].name, name))
            return &clips[i];
    return NULL;
}

static int load_clips(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) {
        fprintf(stderr, "cabaudio: %s: %s\n", dir, strerror(errno));
        return -1;
    }
    struct dirent *e;
    while ((e = readdir(d)) && n_clips < MAX_CLIPS) {
        size_t L = strlen(e->d_name);
        if (L < 5 || strcmp(e->d_name + L - 4, ".wav") || L - 4 >= sizeof clips[0].name)
            continue;
        char path[512];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        clip_t *c = &clips[n_clips];
        uint32_t rate = 0;
        if (wav_load(path, &c->pcm, &c->n, &rate) != 0 || rate != CAB_RATE) {
            fprintf(stderr, "cabaudio: skip %s (need %d Hz mono 16-bit)\n", path, CAB_RATE);
            free(c->pcm);
            c->pcm = NULL;
            continue;
        }
        memcpy(c->name, e->d_name, L - 4);
        c->name[L - 4] = '\0';
        n_clips++;
    }
    closedir(d);
    return n_clips;
}

/* ---- output ------------------------------------------------------------ */

static uint32_t out_seq;

static void send_pkt(const pcm_pkt_t *p)
{
    if (no_net)
        return;
    uint8_t buf[PCM_MAX_PKT];
    int n = pcm_pkt_encode(p, buf, sizeof buf);
    if (n > 0)
        sendto(net_fd, buf, (size_t)n, 0, (const struct sockaddr *)&speaker, sizeof speaker);
}

static void send_start(void)
{
    pcm_pkt_t p;
    memset(&p, 0, sizeof p);
    p.type = PCM_START;
    p.seq = out_seq++;
    p.sample_rate = CAB_RATE;
    p.channels = 1;
    p.bits = 16;
    send_pkt(&p);
}

/* One chunk from the arbiter to the speaker; logs alerts and cuts. */
static void play_chunk(void)
{
    static pcm_pkt_t p;
    cab_chunk_t ci;
    pthread_mutex_lock(&lock);
    arb_next(&arb, (int16_t *)(void *)p.data, CAB_CHUNK, &ci);
    stat_.playing = arb.playing;
    stat_.preempts = arb.preempts;
    stat_.assist_cut = arb.assist_cut;
    stat_.queued_assist = arb.queued[CAB_ASSIST];
    pthread_mutex_unlock(&lock);

    p.type = PCM_DATA;
    p.seq = out_seq++;
    p.n_bytes = CAB_CHUNK * 2;
    send_pkt(&p);
    uint64_t sent = mono_ns();

    pthread_mutex_lock(&lock);
    stat_.chunks++;
    uint64_t lat = 0;
    if (ci.seg_start && ci.level == CAB_SAFETY) {
        stat_.alerts++;
        if (ci.t_event_ns && sent > ci.t_event_ns) {
            lat = sent - ci.t_event_ns;
            stat_.last_lat_ns = lat;
            stat_.sum_lat_ns += lat;
            if (lat > stat_.max_lat_ns)
                stat_.max_lat_ns = lat;
        }
    }
    pthread_mutex_unlock(&lock);

    static int last_level = -1;
    int starts = ci.seg_start && !(ci.level == CAB_ASSIST && last_level == CAB_ASSIST && ci.cut_level < 0);
    if (ci.audio)
        last_level = ci.level;
    else if (ci.level < 0)
        last_level = -1;
    if (starts)
        printf("{\"ev\":\"play\",\"level\":\"%s\",\"clip\":\"%s\",\"cut\":\"%s\",\"lat_us\":%.1f}\n",
               cab_level_name(ci.level), ci.name, ci.cut_level >= 0 ? cab_level_name(ci.cut_level) : "",
               lat / 1e3);
    else if (ci.cut_level >= 0 && !starts)
        printf("{\"ev\":\"cut\",\"level\":\"%s\"}\n", cab_level_name(ci.cut_level));
    if (starts || ci.cut_level >= 0)
        fflush(stdout);
}

static void *playback(void *arg)
{
    int chid = (int)(intptr_t)arg;
    set_fifo(PRIO_CABAUDIO);
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, cd_prio(PRIO_CABAUDIO), PULSE_TICK, 0);
    timer_t tid;
    if (timer_create(CLOCK_MONOTONIC, &ev, &tid) == -1) {
        perror("cabaudio: timer_create");
        exit(1);
    }
    struct itimerspec its;
    its.it_value.tv_sec = 0;
    its.it_value.tv_nsec = (long)TICK_NS;
    its.it_interval = its.it_value;
    timer_settime(tid, 0, &its, NULL);

    uint64_t last_send = 0, ticks = 0, t0 = mono_ns();
    send_start();
    for (;;) {
        struct _pulse pl;
        if (MsgReceivePulse(chid, &pl, sizeof pl, NULL) == -1)
            continue;
        uint64_t now = mono_ns();
        if (pl.code == PULSE_TICK) {
            ticks++;
            if (now - t0 > (ticks + 1) * TICK_NS) {
                pthread_mutex_lock(&lock);
                stat_.late_ticks++;
                pthread_mutex_unlock(&lock);
            }
            if (now - last_send < TICK_NS / 2)
                continue; /* a kick just sent this chunk early */
            if (ticks % 50 == 0)
                send_start(); /* once a second, so a late listener can join */
        } else if (pl.code != PULSE_KICK) {
            continue;
        }
        play_chunk();
        last_send = mono_ns();
    }
    return NULL;
}

/* ---- resource manager -------------------------------------------------- */

static resmgr_connect_funcs_t cfuncs;
static resmgr_io_funcs_t iofuncs;
static iofunc_attr_t attr;

static void kick(void)
{
    if (kick_coid >= 0)
        MsgSendPulse(kick_coid, cd_prio(PRIO_GUARDIAN), PULSE_KICK, 0);
}

/* Only root (guardian, hosd, warden) may play or flush at COMPLIANCE or
 * SAFETY level. The assistant runs as its own user and may only touch the
 * ASSIST level, so it can neither cancel nor imitate a safety alert. */
static int may_use_level(resmgr_context_t *ctp, int level)
{
    if (level == CAB_ASSIST)
        return 1;
    struct _client_info ci;
    if (ConnectClientInfo(ctp->info.scoid, &ci, 0) == -1)
        return 0;
    return ci.cred.euid == 0;
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, RESMGR_OCB_T *ocb)
{
    int st = iofunc_devctl_default(ctp, msg, ocb);
    if (st != (int)_RESMGR_DEFAULT)
        return st;

    switch (msg->i.dcmd) {
    case CAB_DCMD_PLAY: {
        if (msg->i.nbytes < sizeof(cab_play_t))
            return EINVAL;
        cab_play_t req;
        memcpy(&req, _DEVCTL_DATA(msg->i), sizeof req);
        req.clip[sizeof req.clip - 1] = '\0';
        if (req.level < 0 || req.level >= CAB_NLEVELS)
            return EINVAL;
        if (!may_use_level(ctp, req.level))
            return EPERM;
        const clip_t *c = find_clip(req.clip);
        if (!c)
            return ENOENT;
        pthread_mutex_lock(&lock);
        int pre = arb_push(&arb, (cab_level_t)req.level, c->pcm, c->n, 0, req.t_event_ns, c->name);
        pthread_mutex_unlock(&lock);
        if (pre == -2)
            return EBUSY;  /* an assistant clip while a safety alert has the speaker */
        if (pre < 0)
            return ENOMEM; /* tell the caller: a lost alert must not look delivered */
        if (req.level == CAB_SAFETY || pre == 1)
            kick();
        memset(&msg->o, 0, sizeof msg->o);
        return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o);
    }
    case CAB_DCMD_FLUSH: {
        if (msg->i.nbytes < sizeof(int32_t))
            return EINVAL;
        int32_t level;
        memcpy(&level, _DEVCTL_DATA(msg->i), sizeof level);
        if (level < 0 || level >= CAB_NLEVELS)
            return EINVAL;
        if (!may_use_level(ctp, level))
            return EPERM;
        pthread_mutex_lock(&lock);
        int n = arb_flush(&arb, (cab_level_t)level);
        pthread_mutex_unlock(&lock);
        memset(&msg->o, 0, sizeof msg->o);
        msg->o.ret_val = n;
        return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o);
    }
    case CAB_DCMD_STATUS: {
        cab_status_t s;
        pthread_mutex_lock(&lock);
        stat_.queued_assist = arb.queued[CAB_ASSIST];
        s = stat_;
        pthread_mutex_unlock(&lock);
        memset(&msg->o, 0, sizeof msg->o);
        memcpy(_DEVCTL_DATA(msg->o), &s, sizeof s);
        msg->o.nbytes = sizeof s;
        return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o + sizeof s);
    }
    default:
        return ENOSYS;
    }
}

static int io_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb)
{
    int st = iofunc_write_verify(ctp, msg, ocb, NULL);
    if (st != EOK)
        return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;
    size_t nb = _IO_WRITE_GET_NBYTES(msg);
    if (nb == 0 || (nb & 1))
        return EINVAL;
    if (nb > (size_t)CAB_RATE * 2 * 60)
        return EFBIG; /* one write is at most a minute of speech */
    int16_t *pcm = malloc(nb);
    if (!pcm)
        return ENOMEM;
    if (resmgr_msgread(ctp, pcm, nb, sizeof msg->i) != (ssize_t)nb) {
        free(pcm);
        return EIO;
    }
    pthread_mutex_lock(&lock);
    int rc = arb_push(&arb, CAB_ASSIST, pcm, nb / 2, 1, 0, "assist");
    stat_.assist_cut = arb.assist_cut;
    pthread_mutex_unlock(&lock);
    if (rc == -2)
        return EBUSY; /* a safety alert has the speaker */
    if (rc < 0)
        return ENOMEM;
    _IO_SET_WRITE_NBYTES(ctp, nb);
    return _RESMGR_NPARTS(0);
}

static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    int st = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (st != EOK)
        return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;
    cab_status_t s;
    uint32_t q[CAB_NLEVELS];
    pthread_mutex_lock(&lock);
    s = stat_;
    memcpy(q, arb.queued, sizeof q);
    pthread_mutex_unlock(&lock);
    char b[512];
    int n = snprintf(b, sizeof b,
                     "playing %s  queued safety %u compliance %u assist %u  alerts %u  "
                     "preempts %u  assist_cut %u  chunks %u  late_ticks %u  "
                     "alert latency last %.1f us max %.1f us mean %.1f us  clips %d\n",
                     cab_level_name(s.playing), q[CAB_SAFETY], q[CAB_COMPLIANCE], q[CAB_ASSIST],
                     s.alerts, s.preempts, s.assist_cut, s.chunks, s.late_ticks,
                     s.last_lat_ns / 1e3, s.max_lat_ns / 1e3,
                     s.alerts ? s.sum_lat_ns / 1e3 / s.alerts : 0.0, n_clips);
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
    const char *dir = "/data/codriver/alerts", *dest = "10.0.2.2:47200";
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-a") && i + 1 < argc)
            dir = argv[++i];
        else if (!strcmp(argv[i], "-d") && i + 1 < argc)
            dest = argv[++i];
        else if (!strcmp(argv[i], "-n"))
            no_net = 1;
        else {
            fprintf(stderr, "usage: %s [-a DIR] [-d HOST:PORT] [-n]\n", argv[0]);
            return 2;
        }
    }
    set_fifo(PRIO_CABAUDIO);

    if (load_clips(dir) <= 0) {
        fprintf(stderr, "cabaudio: no clips in %s\n", dir);
        return 1;
    }
    /* clips, stacks and the arbiter stay in RAM: no page faults on the alert path */
    if (mlockall(MCL_CURRENT | MCL_FUTURE) == -1)
        perror("cabaudio: mlockall");

    char host[64];
    snprintf(host, sizeof host, "%s", dest);
    char *colon = strrchr(host, ':');
    memset(&speaker, 0, sizeof speaker);
    speaker.sin_family = AF_INET;
    speaker.sin_port = htons((uint16_t)(colon ? atoi(colon + 1) : 47200));
    if (colon)
        *colon = '\0';
    if (inet_pton(AF_INET, host, &speaker.sin_addr) != 1) {
        fprintf(stderr, "cabaudio: bad speaker address %s\n", dest);
        return 2;
    }
    net_fd = socket(AF_INET, SOCK_DGRAM, 0);

    arb_init(&arb);
    stat_.playing = -1;

    dispatch_t *dpp = dispatch_create();
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cfuncs, _RESMGR_IO_NFUNCS, &iofuncs);
    iofuncs.read = io_read;
    iofuncs.write = io_write;
    iofuncs.devctl = io_devctl;
    iofunc_attr_init(&attr, S_IFCHR | 0666, NULL, NULL);
    resmgr_attr_t ra;
    memset(&ra, 0, sizeof ra);
    ra.nparts_max = 1;
    ra.msg_max_size = 4096;
    if (!dpp ||
        resmgr_attach(dpp, &ra, CAB_PATH, _FTYPE_ANY, 0, &cfuncs, &iofuncs, &attr) == -1) {
        perror("cabaudio: resmgr_attach " CAB_PATH);
        return 1;
    }

    int chid = ChannelCreate(_NTO_CHF_PRIVATE);
    kick_coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    pthread_t th;
    pthread_create(&th, NULL, playback, (void *)(intptr_t)chid);

    printf("{\"ev\":\"cabaudio_ready\",\"path\":\"%s\",\"clips\":%d,\"speaker\":\"%s\",\"prio\":%d}\n",
           CAB_PATH, n_clips, no_net ? "none" : dest, PRIO_CABAUDIO);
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
