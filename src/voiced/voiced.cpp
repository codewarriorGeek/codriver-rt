/*
 * voiced: the CoDriver RT speech front end on QNX.
 *
 * Mic PCM arrives as voice-out style packets (src/audio/pcm_wire.h, 16 kHz
 * mono 16-bit) from the cab audio bridge. Each 32 ms frame goes through the
 * Silero VAD; the endpointer (endpoint.c) cuts utterances; Parakeet
 * transcribes each one with the model kept resident; the wake word is
 * matched on the transcript (wake.c): the driver calls "Loomy" anywhere in
 * the sentence. Requests are emitted as JSON lines on stdout and, with -o, as
 * UDP datagrams to the brain.
 *
 * Utterances without the wake word are dropped and their text is never
 * printed or sent: voiced reports only that something was ignored and how
 * long it was. "Loomy" on its own arms a follow-up window, so the
 * next utterance within -w ms is taken as the request.
 *
 * On QNX the service runs under SCHED_SPORADIC (default 15/5, 60 ms budget
 * per 100 ms): it gets its share of the CPU for speech recognition, but once
 * the budget is spent it drops to the low priority, below the safety path,
 * so ASR can never delay a hazard alert.
 *
 *   voiced -m parakeet.bin -v silero.bin [-p 47300] [-t 4] [-o HOST:PORT] [-b]
 *   (-b: send events to brain on the codriver/brain channel)
 *          [-w 8000] [--once] [--no-sporadic]
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sched.h>
#include <sys/dispatch.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "parakeet.h"
#include "whisper.h"

extern "C" {
#include "../audio/pcm_wire.h"
#include "endpoint.h"
#include "wake.h"
#include "hpf.h"
}
#include "../ipc/codriver_ipc.h"

static const int FRAME = 512; /* Silero window at 16 kHz: 32 ms */
static const int RATE = 16000;

static double now_ms()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static void quiet_log(enum ggml_log_level, const char *, void *) {}

struct Out {
    int fd = -1;
    struct sockaddr_in to {};
    bool to_brain = false; /* -b: MsgSend to the codriver/brain channel */
    int brain = -1;

    void emit(const std::string &json)
    {
        printf("%s\n", json.c_str());
        fflush(stdout);
        if (fd >= 0)
            sendto(fd, json.data(), json.size(), 0, (struct sockaddr *)&to, sizeof to);
        if (to_brain) {
            if (brain < 0)
                brain = name_open(BRAIN_NAME, 0);
            if (brain >= 0) {
                brain_msg_t m;
                m.type = BRAIN_MSG_EVENT;
                m.len = (uint16_t)std::min(json.size(), sizeof m.json);
                memcpy(m.json, json.data(), m.len);
                if (MsgSend(brain, &m, offsetof(brain_msg_t, json) + m.len, NULL, 0) == -1) {
                    name_close(brain); /* brain restarted: reconnect next time */
                    brain = -1;
                }
            }
        }
    }
};

static std::string json_str(const char *s)
{
    std::string o = "\"";
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') {
            o += '\\';
            o += (char)c;
        } else if (c < 0x20) {
            char b[8];
            snprintf(b, sizeof b, "\\u%04x", c);
            o += b;
        } else {
            o += (char)c;
        }
    }
    return o + "\"";
}

static std::string fmt(const char *f, ...)
{
    char b[512];
    va_list ap;
    va_start(ap, f);
    vsnprintf(b, sizeof b, f, ap);
    va_end(ap);
    return b;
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
#if defined(__QNX__) && defined(SCHED_SPORADIC)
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
        fprintf(stderr, "voiced: SCHED_SPORADIC failed: %s\n", strerror(rc));
    else
        fprintf(stderr, "voiced: SCHED_SPORADIC prio %d/%d, budget %d ms per %d ms\n",
                hi, lo, budget_ms, period_ms);
#else
    (void)hi; (void)lo; (void)budget_ms; (void)period_ms;
    fprintf(stderr, "voiced: SCHED_SPORADIC not available here, default scheduling\n");
#endif
}

struct Voiced {
    parakeet_context *asr = nullptr;
    whisper_vad_context *vad = nullptr;
    int threads = 4;
    double follow_ms = 8000;
    Out out;

    ep_t ep;
    std::vector<float> hist;   /* recent frames, for the preroll */
    std::vector<float> utt;    /* the open utterance */
    long hist_first = 0;       /* frame number of hist[0] */
    bool debug_text = false;   /* -d: put the heard text in ignored events */
    double armed_until = -1;   /* follow-up window after a bare wake word */
    double t0 = 0;             /* stream start, for event times */

    unsigned long n_cmd = 0, n_wake = 0, n_ignored = 0, n_dropped = 0;

    void reset_stream()
    {
        ep_init(&ep, ep_default_params());
        whisper_vad_reset_state(vad);
        hist.clear();
        utt.clear();
        hist_first = 0;
        armed_until = -1;
        t0 = now_ms();
    }

    double t_s(long frame) const { return frame * (double)FRAME / RATE; }

    void transcribe_and_route()
    {
        const double speech_ms = utt.size() * 1000.0 / RATE;
        const double ts = now_ms();
        parakeet_full_params fp = parakeet_full_default_params(PARAKEET_SAMPLING_GREEDY);
        fp.n_threads = threads;
        int rc = parakeet_full(asr, fp, utt.data(), (int)utt.size());
        const double asr_ms = now_ms() - ts;
        if (rc != 0) {
            fprintf(stderr, "voiced: parakeet_full failed (%d)\n", rc);
            return;
        }
        std::string text;
        for (int i = 0; i < parakeet_full_n_segments(asr); i++)
            text += parakeet_full_get_segment_text(asr, i);
        size_t a = text.find_first_not_of(' ');
        text = a == std::string::npos ? "" : text.substr(a);

        const double t = t_s(ep.end);
        std::vector<char> rbuf(text.size() + 1);
        if (wake_match(text.c_str(), rbuf.data(), rbuf.size())) {
            n_wake++;
            std::string req = rbuf.data();
            if (req.empty()) {
                armed_until = now_ms() + follow_ms;
                out.emit(fmt("{\"ev\":\"wake\",\"t\":%.2f,\"asr_ms\":%.0f}", t, asr_ms));
                return;
            }
            emit_cmd(t, req, speech_ms, asr_ms, "wake");
        } else if (armed_until > 0 && now_ms() <= armed_until && !text.empty() &&
                   !wake_mentions(text.c_str())) {
            emit_cmd(t, text, speech_ms, asr_ms, "follow");
        } else {
            n_ignored++;
            /* what was heard stays private unless -d (tests only) */
            out.emit(fmt("{\"ev\":\"ignored\",\"t\":%.2f,\"speech_ms\":%.0f", t, speech_ms) +
                     (debug_text ? ",\"text\":" + json_str(text.c_str()) : std::string()) + "}");
        }
    }

    void emit_cmd(double t, const std::string &req, double speech_ms, double asr_ms, const char *how)
    {
        n_cmd++;
        armed_until = -1;
        out.emit(fmt("{\"ev\":\"command\",\"t\":%.2f,\"via\":\"%s\",\"speech_ms\":%.0f,\"asr_ms\":%.0f,\"text\":",
                     t, how, speech_ms, asr_ms) + json_str(req.c_str()) + "}");
    }

    /* One 32 ms frame of 16 kHz float samples. */
    void push_frame(const float *f)
    {
        float prob = 0;
        if (whisper_vad_detect_speech_no_reset(vad, f, FRAME) && whisper_vad_n_probs(vad) > 0)
            prob = whisper_vad_probs(vad)[0];

        hist.insert(hist.end(), f, f + FRAME);
        const size_t keep = (size_t)(ep.p.preroll + ep.p.start_frames) * FRAME;
        if (hist.size() > keep) {
            size_t drop = hist.size() - keep;
            hist.erase(hist.begin(), hist.begin() + drop);
            hist_first += (long)(drop / FRAME);
        }

        ep_event_t e = ep_push(&ep, prob);
        if (e == EP_START) {
            size_t from = (size_t)(ep.begin - hist_first) * FRAME;
            utt.assign(hist.begin() + from, hist.end());
        } else if (ep.active) {
            utt.insert(utt.end(), f, f + FRAME);
        }
        if (e == EP_END || e == EP_DROP)
            close_utterance(e);
    }

    void close_utterance(ep_event_t e)
    {
        if (e == EP_DROP) {
            n_dropped++;
        } else {
            /* utt holds frames [begin, frame); keep [begin, end) */
            size_t n = (size_t)(ep.end - ep.begin) * FRAME;
            if (utt.size() > n)
                utt.resize(n);
            transcribe_and_route();
        }
        utt.clear();
        whisper_vad_reset_state(vad);
    }

    void end_of_stream()
    {
        ep_event_t e = ep_flush(&ep);
        if (e != EP_NONE)
            close_utterance(e);
        out.emit(fmt("{\"ev\":\"stream_end\",\"audio_s\":%.2f,\"commands\":%lu,\"wakes\":%lu,"
                     "\"ignored\":%lu,\"dropped\":%lu}",
                     t_s(ep.frame), n_cmd, n_wake, n_ignored, n_dropped));
    }
};

static void usage(const char *a0)
{
    fprintf(stderr, "usage: %s -m parakeet.bin -v silero.bin [-p PORT] [-t THREADS] "
                    "[-o HOST:PORT] [-b] [-w FOLLOW_MS] [-H HIGHPASS_HZ] [-d] [--once] [--no-sporadic]\n", a0);
}

int main(int argc, char **argv)
{
    const char *asr_path = nullptr, *vad_path = nullptr, *out_to = nullptr;
    int port = 47300, threads = 4, follow = 8000;
    float highpass = 0.0f; /* -H: cut cab rumble below this (Hz); 0 = off */
    bool once = false, sporadic = true, to_brain = false, debug_text = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> const char * { return i + 1 < argc ? argv[++i] : nullptr; };
        if (a == "-m") asr_path = next();
        else if (a == "-v") vad_path = next();
        else if (a == "-p") port = atoi(next());
        else if (a == "-t") threads = atoi(next());
        else if (a == "-o") out_to = next();
        else if (a == "-b") to_brain = true;
        else if (a == "-w") follow = atoi(next());
        else if (a == "-H") highpass = (float)atof(next());
        else if (a == "-d") debug_text = true;
        else if (a == "--once") once = true;
        else if (a == "--no-sporadic") sporadic = false;
        else { usage(argv[0]); return 2; }
    }
    if (!asr_path || !vad_path) {
        usage(argv[0]);
        return 2;
    }

    if (sporadic)
        set_sporadic(15, 5, 60, 100);

    whisper_log_set(quiet_log, nullptr);
    parakeet_log_set(quiet_log, nullptr);

    Voiced v;
    v.out.to_brain = to_brain;
    v.threads = threads;
    v.follow_ms = follow;
    v.debug_text = debug_text;

    double t = now_ms();
    v.asr = parakeet_init_from_file_with_params(asr_path, parakeet_context_default_params());
    if (!v.asr) {
        fprintf(stderr, "voiced: cannot load %s\n", asr_path);
        return 1;
    }
    whisper_vad_context_params vp = whisper_vad_default_context_params();
    vp.n_threads = 1;
    vp.use_gpu = false;
    v.vad = whisper_vad_init_from_file_with_params(vad_path, vp);
    if (!v.vad) {
        fprintf(stderr, "voiced: cannot load %s\n", vad_path);
        return 1;
    }
    fprintf(stderr, "voiced: models resident in %.0f ms\n", now_ms() - t);

    if (out_to) {
        std::string s = out_to;
        size_t c = s.rfind(':');
        v.out.fd = socket(AF_INET, SOCK_DGRAM, 0);
        v.out.to.sin_family = AF_INET;
        v.out.to.sin_port = htons((uint16_t)atoi(s.substr(c + 1).c_str()));
        inet_pton(AF_INET, s.substr(0, c).c_str(), &v.out.to.sin_addr);
    }

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    int rcvbuf = 1 << 20; /* ASR runs inline; buffer the mic meanwhile */
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof rcvbuf);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) < 0) {
        perror("bind");
        return 1;
    }
    fprintf(stderr, "voiced: listening for mic audio on udp/%d\n", port);

    bool in_stream = false;
    uint32_t next_seq = 0;
    unsigned long gaps = 0;
    std::vector<float> frame;
    frame.reserve(FRAME);
    hpf_t hpf;
    hpf_init(&hpf, highpass, RATE);
    if (highpass > 0)
        fprintf(stderr, "voiced: high-pass filter at %.0f Hz\n", highpass);

    for (;;) {
        uint8_t buf[PCM_MAX_PKT];
        ssize_t n = recv(fd, buf, sizeof buf, 0);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            perror("recv");
            return 1;
        }
        pcm_pkt_t p;
        if (pcm_pkt_decode(buf, (size_t)n, &p) != 0)
            continue;

        if (p.type == PCM_START) {
            if (p.sample_rate != RATE || p.channels != 1 || p.bits != 16) {
                fprintf(stderr, "voiced: need 16 kHz mono 16-bit, got %u Hz %u ch %u bit\n",
                        p.sample_rate, p.channels, p.bits);
                in_stream = false;
                continue;
            }
            in_stream = true;
            next_seq = p.seq + 1;
            gaps = 0;
            frame.clear();
            hpf_reset(&hpf);
            v.reset_stream();
            fprintf(stderr, "voiced: mic stream started\n");
        } else if (p.type == PCM_DATA && in_stream) {
            if (p.seq != next_seq)
                gaps++;
            next_seq = p.seq + 1;
            for (int i = 0; i + 1 < p.n_bytes; i += 2) {
                int16_t s = (int16_t)(p.data[i] | (p.data[i + 1] << 8));
                frame.push_back(hpf_run(&hpf, s / 32768.0f));
                if ((int)frame.size() == FRAME) {
                    v.push_frame(frame.data());
                    frame.clear();
                }
            }
        } else if (p.type == PCM_END && in_stream) {
            in_stream = false;
            if (gaps)
                fprintf(stderr, "voiced: %lu packet gaps in the stream\n", gaps);
            v.end_of_stream();
            if (once)
                break;
        }
    }
    whisper_vad_free(v.vad);
    parakeet_free(v.asr);
    return 0;
}
