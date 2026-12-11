/*
 * ttsd: text to speech on QNX, in Trevor's voice (Phonon 31M, on the CPU).
 *
 * A resource manager at /dev/tts takes one utterance per write(), so brain
 * (or a shell: echo "Hello" > /dev/tts) can speak. A worker thread
 * synthesises each utterance with Phonon's C interface (ptts-ffi, built for
 * QNX from Rust) and streams the audio to cabaudio at ASSIST level as it is
 * generated, about every 100 ms, so speech starts before the sentence is
 * finished. A safety alert in cabaudio still cuts it off at once.
 *
 * The model stays loaded. The process runs under SCHED_SPORADIC (12, low 4,
 * 60 ms per 100 ms), like voiced: speech synthesis gets its share of the
 * CPU, then drops below everything that matters. Phonon's worker threads
 * are created after the policy is set and inherit it.
 *
 * Spanish: text that starts with "[es] " is spoken by a Piper voice
 * (es_MX-ald-medium) through sherpa-onnx instead. sherpa-onnx 2.0 has no
 * phonemizer of its own, so es_g2p.c turns the Spanish text into the IPA the
 * voice was trained on; the 22,050 Hz audio is resampled to cabaudio's
 * 24,000 Hz and goes through the same queue, priority and cut handling.
 *
 * The text itself is never logged, only its length and timings.
 *
 *   ttsd [-m MODEL_DIR] [-v VOICE] [-t THREADS] [-s ES_VOICE_DIR] [-n]
 *     -m  Phonon checkpoint folder, voices in MODEL_DIR/voices
 *         (default /data/models/phonon-31m-en)
 *     -v  voice name (default Trevor)
 *     -t  synthesis threads (default 2)
 *     -s  Piper voice folder for Spanish (*.onnx and tokens.txt; default
 *         /data/sherpa/models/vits-piper-es_MX-ald-medium; "-" for none, then
 *         Spanish text is read by the English voice)
 *     -n  do not send audio to cabaudio (benchmark)
 */
#define _QNX_SOURCE
#include <devctl.h>
#include <dirent.h>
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
#include "../ipc/codriver_ipc.h"
#include "es_g2p.h"
#include "ptts.h"
#include "resample.h"
#include "sherpa-onnx/c-api/c-api.h"

#define QLEN 8
#define FLUSH_SAMPLES 2400 /* 100 ms at 24 kHz */

typedef struct {
    char text[TTS_MAX_TEXT + 1];
    double t_in_ms; /* when the text arrived */
} utt_t;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static utt_t queue[QLEN];
static int q_head, q_len;
static volatile int cancel_now;
static tts_status_t stat_;

static PttsHandle *tts;
static const SherpaOnnxOfflineTts *es_tts; /* Spanish voice, or NULL */
static int es_rate;
static int cab = -1;
static int no_audio;

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static void set_sporadic(int hi, int lo, int budget_ms, int period_ms)
{
    if (cd_flat()) { /* harness "naive" config: one priority for all, round-robin */
        struct sched_param fp;
        memset(&fp, 0, sizeof fp);
        fp.sched_priority = cd_flat();
        pthread_setschedparam(pthread_self(), SCHED_RR, &fp);
        (void)hi; (void)lo; (void)budget_ms; (void)period_ms;
        return;
    }
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = hi;
    sp.sched_ss_low_priority = lo;
    sp.sched_ss_max_repl = 8;
    sp.sched_ss_init_budget.tv_sec = budget_ms / 1000;
    sp.sched_ss_init_budget.tv_nsec = (budget_ms % 1000) * 1000000L;
    sp.sched_ss_repl_period.tv_sec = period_ms / 1000;
    sp.sched_ss_repl_period.tv_nsec = (period_ms % 1000) * 1000000L;
    int rc = pthread_setschedparam(pthread_self(), SCHED_SPORADIC, &sp);
    if (rc)
        fprintf(stderr, "ttsd: SCHED_SPORADIC failed: %s\n", strerror(rc));
}

/* ---- synthesis --------------------------------------------------------- */

typedef struct {
    int16_t buf[FLUSH_SAMPLES * 2];
    size_t n;
    double t_in_ms, first_ms;
    size_t samples;
    uint32_t cut0;  /* cabaudio's assist_cut when this utterance started */
    int cut;        /* a higher level cut this utterance off */
} speak_ctx_t;

static uint32_t assist_cuts(void)
{
    cab_status_t s;
    if (cab < 0 || devctl(cab, CAB_DCMD_STATUS, &s, sizeof s, NULL) != EOK)
        return 0;
    return s.assist_cut;
}

static void flush_audio(speak_ctx_t *c)
{
    if (c->n == 0)
        return;
    /* an alert cut the start of this answer: stop, do not play the rest after it */
    if (!no_audio && c->first_ms >= 0 && assist_cuts() != c->cut0) {
        c->cut = 1;
        cancel_now = 1;
        c->n = 0;
        return;
    }
    if (!no_audio && cab >= 0 && write(cab, c->buf, c->n * 2) != (ssize_t)(c->n * 2)) {
        if (errno == EBUSY) { /* a safety alert has the speaker: stop this answer */
            c->cut = 1;
            cancel_now = 1;
            c->n = 0;
            return;
        }
        if (errno == EBADF || errno == ESRCH) { /* cabaudio restarted: reconnect */
            close(cab);
            cab = open(CAB_PATH, O_RDWR);
            if (cab >= 0 && write(cab, c->buf, c->n * 2) == (ssize_t)(c->n * 2))
                goto written;
        }
        fprintf(stderr, "ttsd: write to cabaudio: %s\n", strerror(errno));
    }
written:
    if (c->first_ms < 0)
        c->first_ms = now_ms();
    c->n = 0;
}

static bool on_frame(const float *pcm, size_t n, void *user)
{
    speak_ctx_t *c = user;
    for (size_t i = 0; i < n; i++) {
        float x = pcm[i] * 32767.0f;
        if (x > 32767.0f) x = 32767.0f;
        if (x < -32768.0f) x = -32768.0f;
        c->buf[c->n++] = (int16_t)x;
        if (c->n == FLUSH_SAMPLES)
            flush_audio(c);
    }
    c->samples += n;
    return !cancel_now;
}

/* sherpa-onnx hands over the audio of each sentence as it is made */
static int32_t on_es_audio(const float *pcm, int32_t n, float progress, void *user)
{
    (void)progress;
    if (n <= 0)
        return !cancel_now;
    size_t m = resample_len((size_t)n, es_rate, CAB_RATE);
    float *out = malloc(m * sizeof *out);
    if (!out)
        return 0;
    resample(pcm, (size_t)n, es_rate, out, CAB_RATE);
    bool go = on_frame(out, m, user);
    free(out);
    return go ? 1 : 0;
}

#define ES_MAX_CPS 4096
#define ES_MAX_SENT 32

static bool speak_es(const char *text, speak_ctx_t *c)
{
    static int32_t cps[ES_MAX_CPS], lens[ES_MAX_SENT];
    int ns = 0;
    int n = es_phonemize(text, cps, ES_MAX_CPS, lens, ES_MAX_SENT, &ns);
    if (n <= 0 || ns <= 0)
        return true; /* nothing to say */
    SherpaOnnxGenerationConfig g;
    memset(&g, 0, sizeof g);
    g.speed = 1.0f;
    g.silence_scale = 0.2f;
    g.phoneme_codepoints = cps;
    g.phoneme_codepoints_lens = lens;
    g.phoneme_codepoints_num_sentences = ns;
    const SherpaOnnxGeneratedAudio *a = SherpaOnnxOfflineTtsGenerateWithConfig(es_tts, text, &g, on_es_audio, c);
    if (!a)
        return false;
    SherpaOnnxDestroyOfflineTtsGeneratedAudio(a);
    return true;
}

static void *worker(void *arg)
{
    (void)arg;
    static speak_ctx_t c;
    for (;;) {
        utt_t u;
        pthread_mutex_lock(&lock);
        while (q_len == 0)
            pthread_cond_wait(&cv, &lock);
        u = queue[q_head];
        q_head = (q_head + 1) % QLEN;
        q_len--;
        stat_.queued = (uint32_t)q_len;
        stat_.busy = 1;
        cancel_now = 0;
        pthread_mutex_unlock(&lock);

        memset(&c, 0, sizeof c);
        c.t_in_ms = u.t_in_ms;
        c.first_ms = -1;
        c.cut0 = assist_cuts();
        double t0 = now_ms();
        PttsResult r;
        memset(&r, 0, sizeof r);
        bool es = !strncmp(u.text, "[es] ", 5);
        bool ok = es && es_tts ? speak_es(u.text + 5, &c) : ptts_speak(tts, es ? u.text + 5 : u.text, on_frame, &c, &r);
        if (!cancel_now)
            flush_audio(&c);
        double t1 = now_ms();

        double audio_s = c.samples / (double)CAB_RATE;
        pthread_mutex_lock(&lock);
        stat_.busy = 0;
        if (c.cut)
            stat_.cut++;
        else if (cancel_now)
            stat_.cancelled++;
        else
            stat_.spoken++;
        stat_.last_ttfa_ms = c.first_ms >= 0 ? c.first_ms - c.t_in_ms : -1;
        stat_.last_rtf = audio_s > 0 ? (t1 - t0) / 1e3 / audio_s : 0;
        tts_status_t s = stat_;
        pthread_mutex_unlock(&lock);

        if (!ok && !cancel_now)
            fprintf(stderr, "ttsd: speak failed: %s\n", es ? "Spanish voice" : ptts_last_error(tts));
        printf("{\"ev\":\"spoke\",\"lang\":\"%s\",\"chars\":%zu,\"audio_s\":%.2f,\"first_audio_ms\":%.0f,"
               "\"synth_ms\":%.0f,\"rtf\":%.2f,\"cancelled\":%s,\"cut\":%s}\n",
               es ? "es" : "en", strlen(u.text), audio_s, s.last_ttfa_ms, t1 - t0, s.last_rtf,
               cancel_now && !c.cut ? "true" : "false", c.cut ? "true" : "false");
        fflush(stdout);
    }
    return NULL;
}

/* ---- resource manager -------------------------------------------------- */

static resmgr_connect_funcs_t cfuncs;
static resmgr_io_funcs_t iofuncs;
static iofunc_attr_t attr;

static int io_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb)
{
    int st = iofunc_write_verify(ctp, msg, ocb, NULL);
    if (st != EOK)
        return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;
    size_t nb = _IO_WRITE_GET_NBYTES(msg);
    if (nb > TTS_MAX_TEXT)
        return EFBIG;
    utt_t u;
    memset(&u, 0, sizeof u);
    if (nb && resmgr_msgread(ctp, u.text, nb, sizeof msg->i) != (ssize_t)nb)
        return EIO;
    u.text[nb] = '\0';
    size_t L = strlen(u.text);
    while (L && (u.text[L - 1] == '\n' || u.text[L - 1] == '\r' || u.text[L - 1] == ' '))
        u.text[--L] = '\0';
    u.t_in_ms = now_ms();

    if (L) {
        pthread_mutex_lock(&lock);
        if (q_len == QLEN) {
            pthread_mutex_unlock(&lock);
            return EAGAIN;
        }
        queue[(q_head + q_len) % QLEN] = u;
        q_len++;
        stat_.queued = (uint32_t)q_len;
        pthread_cond_signal(&cv);
        pthread_mutex_unlock(&lock);
    }
    _IO_SET_WRITE_NBYTES(ctp, nb);
    return _RESMGR_NPARTS(0);
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, RESMGR_OCB_T *ocb)
{
    int st = iofunc_devctl_default(ctp, msg, ocb);
    if (st != (int)_RESMGR_DEFAULT)
        return st;
    switch (msg->i.dcmd) {
    case TTS_DCMD_CANCEL: {
        pthread_mutex_lock(&lock);
        q_len = 0;
        stat_.queued = 0;
        cancel_now = 1;
        pthread_mutex_unlock(&lock);
        if (cab >= 0) {
            int32_t level = CAB_ASSIST;
            devctl(cab, CAB_DCMD_FLUSH, &level, sizeof level, NULL);
        }
        memset(&msg->o, 0, sizeof msg->o);
        return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o);
    }
    case TTS_DCMD_STATUS: {
        tts_status_t s;
        pthread_mutex_lock(&lock);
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

static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    int st = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (st != EOK)
        return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;
    tts_status_t s;
    pthread_mutex_lock(&lock);
    s = stat_;
    pthread_mutex_unlock(&lock);
    char b[256];
    int n = snprintf(b, sizeof b,
                     "%s  queued %u  spoken %u  cancelled %u  cut %u  first audio %.0f ms  rtf %.2f\n",
                     s.busy ? "speaking" : "idle", s.queued, s.spoken, s.cancelled, s.cut,
                     s.last_ttfa_ms, s.last_rtf);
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

/* The Spanish voice: DIR holds one *.onnx (Piper, exported by sherpa-onnx) and tokens.txt. */
static void load_spanish(const char *dir, int threads)
{
    char model[512] = "", tokens[512];
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        size_t L = strlen(e->d_name);
        if (L > 5 && !strcmp(e->d_name + L - 5, ".onnx")) {
            snprintf(model, sizeof model, "%s/%s", dir, e->d_name);
            break;
        }
    }
    if (d)
        closedir(d);
    snprintf(tokens, sizeof tokens, "%s/tokens.txt", dir);
    if (!model[0] || access(tokens, R_OK)) {
        fprintf(stderr, "ttsd: no Spanish voice in %s; Spanish is read by the English voice\n", dir);
        return;
    }
    SherpaOnnxOfflineTtsConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.model.vits.model = model;
    cfg.model.vits.tokens = tokens;
    cfg.model.vits.noise_scale = 0.667f;
    cfg.model.vits.noise_scale_w = 0.8f;
    cfg.model.vits.length_scale = 1.0f;
    cfg.model.num_threads = threads > 0 ? threads : 2;
    cfg.model.provider = "cpu";
    cfg.max_num_sentences = 1; /* hand over audio sentence by sentence */
    es_tts = SherpaOnnxCreateOfflineTts(&cfg);
    if (!es_tts) {
        fprintf(stderr, "ttsd: cannot load the Spanish voice %s\n", model);
        return;
    }
    es_rate = SherpaOnnxOfflineTtsSampleRate(es_tts);
    /* warm-up, unheard, like the English voice */
    static speak_ctx_t w;
    int saved = no_audio;
    no_audio = 1;
    w.first_ms = -1;
    speak_es("Listo.", &w);
    no_audio = saved;
}

int main(int argc, char **argv)
{
    const char *model = "/data/models/phonon-31m-en", *voice = "Trevor", *threads = "2";
    const char *es_dir = "/data/sherpa/models/vits-piper-es_MX-ald-medium";
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-m") && i + 1 < argc)
            model = argv[++i];
        else if (!strcmp(argv[i], "-v") && i + 1 < argc)
            voice = argv[++i];
        else if (!strcmp(argv[i], "-t") && i + 1 < argc)
            threads = argv[++i];
        else if (!strcmp(argv[i], "-s") && i + 1 < argc)
            es_dir = argv[++i];
        else if (!strcmp(argv[i], "-n"))
            no_audio = 1;
        else {
            fprintf(stderr, "usage: %s [-m MODEL_DIR] [-v VOICE] [-t THREADS] [-s ES_VOICE_DIR|-] [-n]\n", argv[0]);
            return 2;
        }
    }

    /* before the model loads, so Phonon's worker threads inherit it */
    set_sporadic(12, 4, 60, 100);
    setenv("RAYON_NUM_THREADS", threads, 1);

    double t0 = now_ms();
    tts = ptts_new(model, PTTS_UNIT_CPU, "en");
    if (!tts) {
        fprintf(stderr, "ttsd: load %s: %s\n", model, ptts_last_error(NULL));
        return 1;
    }
    if (!ptts_set_voice(tts, voice)) {
        fprintf(stderr, "ttsd: no voice %s; the model has:", voice);
        for (const char *v = ptts_voices(tts); *v; v += strlen(v) + 1)
            fprintf(stderr, " %s", v);
        fprintf(stderr, "\n");
        return 1;
    }
    ptts_set_seed(tts, 1); /* the same text gives the same audio */
    /* warm-up: the first utterance after loading is several times slower
     * (about 850 ms to first audio instead of 250 ms); pay it here, unheard */
    {
        static speak_ctx_t w;
        PttsResult r;
        int saved = no_audio;
        no_audio = 1;
        w.first_ms = -1;
        ptts_speak(tts, "Ready to drive.", on_frame, &w, &r);
        no_audio = saved;
    }
    if (strcmp(es_dir, "-"))
        load_spanish(es_dir, atoi(threads));
    double load_ms = now_ms() - t0;

    if (!no_audio) {
        for (int i = 0; i < 50 && cab < 0; i++) {
            cab = open(CAB_PATH, O_RDWR);
            if (cab < 0) {
                struct timespec ts = {0, 100000000L};
                nanosleep(&ts, NULL);
            }
        }
        if (cab < 0)
            fprintf(stderr, "ttsd: %s not available, audio is dropped\n", CAB_PATH);
    }

    dispatch_t *dpp = dispatch_create();
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cfuncs, _RESMGR_IO_NFUNCS, &iofuncs);
    iofuncs.write = io_write;
    iofuncs.read = io_read;
    iofuncs.devctl = io_devctl;
    iofunc_attr_init(&attr, S_IFCHR | 0666, NULL, NULL);
    resmgr_attr_t ra;
    memset(&ra, 0, sizeof ra);
    ra.nparts_max = 1;
    ra.msg_max_size = 2048;
    if (!dpp || resmgr_attach(dpp, &ra, TTS_PATH, _FTYPE_ANY, 0, &cfuncs, &iofuncs, &attr) == -1) {
        perror("ttsd: resmgr_attach " TTS_PATH);
        return 1;
    }

    pthread_t th;
    pthread_create(&th, NULL, worker, NULL);
    printf("{\"ev\":\"ttsd_ready\",\"path\":\"%s\",\"voice\":\"%s\",\"spanish\":%s,\"threads\":%s,"
           "\"load_ms\":%.0f,\"sched\":\"sporadic 12/4 60ms/100ms\"}\n",
           TTS_PATH, voice, es_tts ? "true" : "false", threads, load_ms);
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
