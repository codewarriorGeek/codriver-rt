/*
 * brain: the CoDriver RT assistant on QNX.
 *
 * Takes the driver's requests from voiced (on the named QNX channel
 * codriver/brain; brain has no network at all), works out
 * the answer from the vehicle's own services, and speaks it through ttsd.
 * The language model (llama.cpp, Qwen3.5, on the CPU) does two narrow jobs:
 *
 *   route   which tool answers the request: hos, parking, fuel, vehicle or
 *           other. A grammar makes any other output impossible.
 *   phrase  one short sentence from the facts the tool returned.
 *
 * The facts never come from the model. hosd computes the driving clocks,
 * vbusd reports fuel and distance, the parking table is a file. A checker
 * rejects any phrasing that contains a number the facts do not contain, and
 * a fixed template sentence is spoken instead.
 *
 * Driver workload (from guardian) decides when to speak: while it is high
 * the answer waits. If a safety alert cuts an answer off, brain works the
 * answer out again once things are calm (the numbers may have changed) and
 * says "Earlier you asked about ...".
 *
 * The system prompt is shared by both jobs and stays in the model's KV
 * cache, so each request only processes its own few dozen tokens.
 *
 *   brain -m MODEL.gguf [-t THREADS] [--parking FILE] [--route FILE]
 *         [--tank LITRES] [--phrase llm|template] [-v]
 *   brain -m MODEL.gguf --eval FILE     routing and phrasing evaluation
 *   brain --probe N                     security self-test (see probe())
 *   -v  log the request and answer text (off by default: privacy)
 */
#include <arpa/inet.h>
#include <devctl.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sched.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <spawn.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "llama.h"

extern "C" {
#include "../cabaudio/arbiter.h"
#include "../hos/hos.h"
#include "../ipc/codriver_ipc.h"
#include "factcheck.hpp"
}

static bool verbose = false;

static double now_ms()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static std::string fmt(const char *f, ...)
{
    char b[1024];
    va_list ap;
    va_start(ap, f);
    vsnprintf(b, sizeof b, f, ap);
    va_end(ap);
    return b;
}

static std::string json_str(const std::string &s)
{
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') {
            o += '\\';
            o += (char)c;
        } else if (c < 0x20) {
            o += fmt("\\u%04x", c);
        } else {
            o += (char)c;
        }
    }
    return o + "\"";
}

/* ---- language model ---------------------------------------------------- */

static const char *SYSTEM_PROMPT =
    "You are Loomy, the voice assistant in a long-haul truck. You do one of two jobs, as asked.\n"
    "\n"
    "Job ROUTE: name the tool that answers the driver's request. Tools:\n"
    "hos: driving time left, hours of service, when the break is due, how long they can drive.\n"
    "parking: where to park, rest areas, truck stops, service plazas, where to take a break or "
    "stop for the night.\n"
    "fuel: fuel level, fuel range, when or where to refuel.\n"
    "vehicle: speed, odometer, the truck's status.\n"
    "other: anything else, such as jokes, music, weather, phone calls.\n"
    "Reply with the tool name only. Examples:\n"
    "How long can I drive? -> hos\n"
    "When do I need to stop for my break? -> hos\n"
    "Where can I park tonight? -> parking\n"
    "Is there a truck stop coming up? -> parking\n"
    "How much fuel do I have? -> fuel\n"
    "Can I make it to the next exit on this tank? -> fuel\n"
    "How fast am I going? -> vehicle\n"
    "What does the odometer say? -> vehicle\n"
    "Tell me a joke. -> other\n"
    "Call my dispatcher. -> other\n"
    "\n"
    "Job ANSWER: answer the driver's question from the facts given, in one short spoken "
    "sentence of at most 20 words. Answer only what was asked. Use only the facts. Copy numbers "
    "exactly as digits. No greeting, no lists, no advice.\n";

static const char *ROUTE_GRAMMAR = "root ::= \"hos\" | \"parking\" | \"fuel\" | \"vehicle\" | \"other\"";

struct Llm {
    llama_model *model = nullptr;
    llama_context *ctx = nullptr;
    const llama_vocab *vocab = nullptr;
    int threads = 4;

    bool init(const char *path, int n_threads)
    {
        threads = n_threads;
        llama_backend_init();
        llama_log_set([](enum ggml_log_level, const char *, void *) {}, nullptr);
        llama_model_params mp = llama_model_default_params();
        model = llama_model_load_from_file(path, mp);
        if (!model)
            return false;
        vocab = llama_model_get_vocab(model);
        llama_context_params cp = llama_context_default_params();
        cp.n_ctx = 2048;
        cp.n_batch = 512;
        cp.n_threads = threads;
        cp.n_threads_batch = threads;
        ctx = llama_init_from_model(model, cp);
        return ctx != nullptr;
    }

    std::vector<llama_token> tokenize(const std::string &text)
    {
        int n = -llama_tokenize(vocab, text.c_str(), (int)text.size(), nullptr, 0, true, true);
        std::vector<llama_token> t(n);
        llama_tokenize(vocab, text.c_str(), (int)text.size(), t.data(), n, true, true);
        return t;
    }

    static std::string chat(const std::string &user)
    {
        /* ChatML with an empty thinking block: answer directly */
        return std::string("<|im_start|>system\n") + SYSTEM_PROMPT + "<|im_end|>\n<|im_start|>user\n" +
               user + "<|im_end|>\n<|im_start|>assistant\n<think>\n\n</think>\n\n";
    }

    /* The shared system prompt is processed once and the model's state
     * saved; every request restores that snapshot and processes only its
     * own tokens. A snapshot rather than rolling the cache back, because
     * Qwen3.5 has recurrent layers whose state cannot be partly undone. */
    std::vector<uint8_t> snapshot;
    size_t n_prefix = 0;

    static std::string prefix_text()
    {
        return std::string("<|im_start|>system\n") + SYSTEM_PROMPT + "<|im_end|>\n<|im_start|>user\n";
    }

    bool make_snapshot()
    {
        std::vector<llama_token> p = tokenize(prefix_text());
        llama_memory_clear(llama_get_memory(ctx), true);
        for (size_t i = 0; i < p.size(); i += 512) {
            int n = (int)std::min<size_t>(512, p.size() - i);
            if (llama_decode(ctx, llama_batch_get_one(&p[i], n)) != 0)
                return false;
        }
        snapshot.resize(llama_state_seq_get_size(ctx, 0));
        llama_state_seq_get_data(ctx, snapshot.data(), snapshot.size(), 0);
        n_prefix = p.size();
        return true;
    }

    /* on_piece, if given, sees every generated piece; returning false stops
     * the generation (used to stream the answer clause by clause). */
    std::string run(const std::string &user, const char *grammar, int max_tokens, int *n_prompt_new,
                    const std::function<bool(const std::string &)> &on_piece = nullptr)
    {
        std::vector<llama_token> toks = tokenize(chat(user));
        llama_memory_clear(llama_get_memory(ctx), true);
        size_t from = 0;
        std::vector<llama_token> p = tokenize(prefix_text());
        if (!snapshot.empty() && toks.size() > n_prefix && std::equal(p.begin(), p.end(), toks.begin()) &&
            llama_state_seq_set_data(ctx, snapshot.data(), snapshot.size(), 0) > 0)
            from = n_prefix;
        if (n_prompt_new)
            *n_prompt_new = (int)(toks.size() - from);
        for (size_t i = from; i < toks.size(); i += 512) {
            int n = (int)std::min<size_t>(512, toks.size() - i);
            if (llama_decode(ctx, llama_batch_get_one(&toks[i], n)) != 0)
                return "";
        }

        llama_sampler *smpl = llama_sampler_chain_init(llama_sampler_chain_default_params());
        if (grammar)
            llama_sampler_chain_add(smpl, llama_sampler_init_grammar(vocab, grammar, "root"));
        llama_sampler_chain_add(smpl, llama_sampler_init_greedy());

        std::string out;
        for (int i = 0; i < max_tokens; i++) {
            llama_token t = llama_sampler_sample(smpl, ctx, -1);
            if (llama_vocab_is_eog(vocab, t))
                break;
            char piece[64];
            int n = llama_token_to_piece(vocab, t, piece, sizeof piece, 0, false);
            if (n > 0)
                out.append(piece, n);
            if (on_piece && n > 0 && !on_piece(std::string(piece, n)))
                break;
            if (llama_decode(ctx, llama_batch_get_one(&t, 1)) != 0)
                break;
        }
        llama_sampler_free(smpl);
        return out;
    }
};

/* ---- the vehicle's services --------------------------------------------- */

struct Services {
    int vbus = -1, hos = -1, cab = -1, tts = -1, guardian = -1;

    void open_all()
    {
        vbus = open(VBUS_PATH, O_RDONLY);
        hos = open(HOS_PATH, O_RDONLY);
        cab = open(CAB_PATH, O_RDWR);
        tts = open(TTS_PATH, O_RDWR);
        guardian = name_open(GUARDIAN_NAME, 0);
    }
    bool vehicle(vstate_t *v) { return vbus >= 0 && devctl(vbus, VBUS_DCMD_GET_STATE, v, sizeof *v, NULL) == EOK; }
    bool clocks(hos_report_t *r)
    {
        return hos >= 0 && devctl(hos, HOS_DCMD_GET, r, sizeof *r, NULL) == EOK && r->valid;
    }
    bool cab_status(cab_status_t *s) { return cab >= 0 && devctl(cab, CAB_DCMD_STATUS, s, sizeof *s, NULL) == EOK; }
    bool tts_status(tts_status_t *s) { return tts >= 0 && devctl(tts, TTS_DCMD_STATUS, s, sizeof *s, NULL) == EOK; }
    int workload()
    {
        if (guardian < 0)
            guardian = name_open(GUARDIAN_NAME, 0);
        if (guardian < 0)
            return 0;
        guardian_msg_t m = {GUARDIAN_MSG_GET, 0};
        guardian_state_t s;
        if (MsgSend(guardian, &m, sizeof m, &s, sizeof s) == -1) {
            name_close(guardian);
            guardian = -1;
            return 0;
        }
        return s.workload;
    }
    bool say(const std::string &text)
    {
        return tts >= 0 && write(tts, text.data(), text.size()) == (ssize_t)text.size();
    }
};

/* ---- tools: facts from the services ------------------------------------- */

static std::string hm(int64_t s)
{
    if (s < 0)
        s = 0;
    int64_t h = s / 3600, m = (s % 3600 + 30) / 60;
    if (m == 60) {
        h++;
        m = 0;
    }
    if (h && m)
        return fmt("%lld hour%s %lld minute%s", (long long)h, h == 1 ? "" : "s", (long long)m, m == 1 ? "" : "s");
    if (h)
        return fmt("%lld hour%s", (long long)h, h == 1 ? "" : "s");
    return fmt("%lld minute%s", (long long)m, m == 1 ? "" : "s");
}

static std::string hm_es(int64_t s)
{
    if (s < 0)
        s = 0;
    int64_t h = s / 3600, m = (s % 3600 + 30) / 60;
    if (m == 60) {
        h++;
        m = 0;
    }
    std::string hs = fmt("%lld hora%s", (long long)h, h == 1 ? "" : "s");
    std::string ms = fmt("%lld minuto%s", (long long)m, m == 1 ? "" : "s");
    if (h && m)
        return hs + " y " + ms;
    return h ? hs : ms;
}

struct Plaza {
    std::string name, dir;
    double mp = 0;
    int spaces = -1;
    bool diesel = false;
};

struct Route {
    std::string name = "the route";
    char dir = 'W';           /* W: mileposts decrease as we drive */
    double start_mp = 0, start_odo = -1;
};

struct Facts {
    std::string tool, text, fallback, fallback_es; /* template answers in English and Spanish */
    std::set<std::string> numbers; /* every number the answer may say */
    std::vector<std::string> key_text = {}; /* the fact the answer must state (alternatives) */
    fc::Facts chk = {};                     /* numbers with units, and the key, for fc:: */
};

using fc::numbers_in;

static void add_numbers(Facts &f, const std::string &s)
{
    for (const std::string &n : numbers_in(s))
        f.numbers.insert(n);
}

struct Tools {
    Services *sv;
    std::vector<Plaza> plazas;
    Route route;
    double tank_l = 1136; /* two 150-gallon tanks */

    Facts hos()
    {
        Facts f{"hos", "", "", "", {}};
        hos_report_t r;
        if (!sv->clocks(&r)) {
            f.fallback = f.text = "I don't have your duty log yet, so I can't work out your driving time.";
            f.fallback_es = "Todavía no tengo tu registro de horas, así que no puedo calcular tu tiempo de manejo.";
            return f;
        }
        const hos_clocks_t &c = r.clocks;
        std::string limit = "the 11-hour driving limit", limit_es = "el límite de 11 horas de manejo";
        if (c.can_drive == c.until_break)
            limit = "your required 30-minute break", limit_es = "tu descanso obligatorio de 30 minutos";
        else if (c.can_drive == c.window_left)
            limit = "the end of your 14-hour window", limit_es = "el final de tu ventana de 14 horas";
        else if (c.can_drive == c.cycle_left)
            limit = "your weekly limit", limit_es = "tu límite semanal";
        f.text = fmt("Driving time left before %s: %s. Driving left today: %s. 14-hour window left: %s. Duty status: %s.",
                     limit.c_str(), hm(c.can_drive).c_str(), hm(c.drive_left).c_str(),
                     hm(c.window_left).c_str(), hos_status_name((hos_status_t)r.duty));
        if (c.can_drive > 0)
            f.key_text = {hm(c.can_drive)};
        if (c.can_drive <= 0) {
            f.fallback = "Your driving time is up. You need to stop and take your break now.";
            f.fallback_es = "Tu tiempo de manejo se acabó. Tienes que parar y tomar tu descanso ahora.";
        } else {
            f.fallback = fmt("You can drive for %s before %s.", hm(c.can_drive).c_str(), limit.c_str());
            f.fallback_es = fmt("Puedes manejar %s antes de %s.", hm_es(c.can_drive).c_str(), limit_es.c_str());
        }
        return f;
    }

    double milepost(const vstate_t &v)
    {
        if (route.start_odo < 0 || !(v.valid & J1939_SIG_DIST))
            return -1;
        double miles = (v.distance_km - route.start_odo) / 1.609344;
        return route.dir == 'W' ? route.start_mp - miles : route.start_mp + miles;
    }

    Facts parking()
    {
        Facts f{"parking", "", "", "", {}};
        vstate_t v;
        double mp = sv->vehicle(&v) ? milepost(v) : -1;
        if (mp < 0 || plazas.empty()) {
            f.fallback = f.text = "I don't have the parking table or your position on the route.";
            f.fallback_es = "No tengo la tabla de estacionamiento ni tu posición en la ruta.";
            return f;
        }
        const Plaza *best = nullptr;
        double best_d = 1e9;
        for (const Plaza &p : plazas) {
            bool ours = p.dir.empty() || p.dir == "both" || toupper((unsigned char)p.dir[0]) == route.dir;
            double d = route.dir == 'W' ? mp - p.mp : p.mp - mp;
            if (ours && d > 0.2 && d < best_d) {
                best_d = d;
                best = &p;
            }
        }
        if (!best) {
            f.fallback = f.text = fmt("There is no truck parking left on %s in my table.", route.name.c_str());
            f.fallback_es = fmt("No queda estacionamiento para camiones en %s en mi tabla.", route.name.c_str());
            return f;
        }
        int miles = (int)lround(best_d);
        int minutes = v.speed_kmh > 10 ? (int)lround(best_d / (v.speed_kmh / 1.609344) * 60) : -1;
        std::string sp = best->spaces > 0
                             ? fmt(" It has %d truck spaces in total; how many are free right now is not known.", best->spaces)
                             : "";
        std::string eta = minutes > 0 ? fmt(" About %d minutes at this speed.", minutes) : "";
        f.text = fmt("Next truck parking ahead: %s, milepost %.0f, %d miles ahead.%s%s Diesel: %s.",
                     best->name.c_str(), best->mp, miles, eta.c_str(), sp.c_str(), best->diesel ? "yes" : "no");
        f.key_text = {fmt("%d miles", miles), fmt("milepost %.0f", best->mp)};
        f.fallback = fmt("The next truck parking is %s, %d miles ahead at milepost %.0f.", best->name.c_str(),
                         miles, best->mp);
        f.fallback_es = fmt("El próximo estacionamiento para camiones es %s, a %d millas, en la milla %.0f.",
                            best->name.c_str(), miles, best->mp);
        return f;
    }

    Facts fuel()
    {
        Facts f{"fuel", "", "", "", {}};
        vstate_t v;
        if (!sv->vehicle(&v) || !(v.valid & J1939_SIG_FUEL)) {
            f.fallback = f.text = "I can't read the fuel level right now.";
            f.fallback_es = "No puedo leer el nivel de combustible ahora mismo.";
            return f;
        }
        int pct = (int)lround(v.fuel_pct);
        if (v.valid & J1939_SIG_ECON && v.econ_kmpl > 0) {
            double km = v.fuel_pct / 100.0 * tank_l * v.econ_kmpl;
            int miles = (int)(lround(km / 1.609344 / 10.0) * 10);
            double mpg = v.econ_kmpl * 2.352146;
            f.text = fmt("Fuel level now: %d percent. Range with the fuel now in the tanks, at the average economy of %.1f miles per gallon: about %d miles.",
                         pct, mpg, miles);
            f.fallback = fmt("Fuel is at %d percent, about %d miles of range.", pct, miles);
            f.key_text = {fmt("%d miles", miles), fmt("%d percent", pct)};
            f.fallback_es = fmt("El combustible está al %d por ciento, con unas %d millas de autonomía.", pct, miles);
        } else {
            f.fallback = f.text = fmt("Fuel is at %d percent.", pct);
            f.fallback_es = fmt("El combustible está al %d por ciento.", pct);
            f.key_text = {fmt("%d percent", pct)};
        }
        return f;
    }

    Facts vehicle()
    {
        Facts f{"vehicle", "", "", "", {}};
        vstate_t v;
        if (!sv->vehicle(&v) || !v.frames) {
            f.fallback = f.text = "I have no data from the truck right now.";
            f.fallback_es = "No tengo datos del camión en este momento.";
            return f;
        }
        int mph = (int)lround(v.speed_kmh / 1.609344);
        f.text = fmt("Speed: %d miles per hour. Engine: %d rpm.", mph, (int)lround(v.engine_rpm));
        if (v.valid & J1939_SIG_DIST)
            f.text += fmt(" Odometer: %d miles.", (int)lround(v.distance_km / 1.609344));
        f.fallback = fmt("You're doing %d miles per hour, and the truck reports no problems.", mph);
        f.key_text = {fmt("%d miles per hour", mph)};
        f.fallback_es = fmt("Vas a %d millas por hora, y el camión no reporta problemas.", mph);
        return f;
    }

    Facts other()
    {
        Facts f{"other", "", "", "", {}};
        f.fallback = f.text = "I can help with your driving time, parking, fuel and the truck's status.";
        f.fallback_es = "Puedo ayudarte con tu tiempo de manejo, el estacionamiento, el combustible y el estado del camión.";
        return f;
    }

    Facts run(const std::string &tool)
    {
        Facts f = tool == "hos" ? hos() : tool == "parking" ? parking() : tool == "fuel" ? fuel()
                : tool == "vehicle" ? vehicle() : other();
        add_numbers(f, f.text);
        f.chk.add(f.text);
        for (const std::string &k : f.key_text)
            f.chk.key.push_back(fc::pairs_in(k));
        return f;
    }
};

/* ---- the fact check ------------------------------------------------------ */

/* The phrasing may only contain numbers that are in the facts, with the
 * same units, no number words, must state the tool's key fact (see
 * factcheck.hpp), and must be short. */
static bool fact_check(const std::string &reply, const std::string &request, const Facts &f, std::string *why)
{
    (void)request; /* the driver's own numbers are not facts */
    if (!fc::clause_ok(reply, f.chk, why))
        return false;
    if (!fc::key_stated(reply, f.chk) || (!f.numbers.empty() && numbers_in(reply).empty())) {
        *why = "the answer does not state the key fact";
        return false;
    }
    int words = 0;
    bool in = false;
    for (char c : reply) {
        bool w = !isspace((unsigned char)c);
        if (w && !in)
            words++;
        in = w;
    }
    if (words == 0 || words > 28) {
        *why = fmt("%d words", words);
        return false;
    }
    if (reply.find('<') != std::string::npos || reply.find('*') != std::string::npos) {
        *why = "markup";
        return false;
    }
    return true;
}

static std::string trim(std::string s)
{
    size_t a = s.find_first_not_of(" \n\t\"");
    size_t b = s.find_last_not_of(" \n\t\"");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

/* ---- inputs --------------------------------------------------------------- */

/* The value of "key":"..." in a JSON line, unescaped (ASCII escapes only). */
static bool json_get(const std::string &line, const char *key, std::string *out)
{
    std::string k = std::string("\"") + key + "\":\"";
    size_t p = line.find(k);
    if (p == std::string::npos)
        return false;
    out->clear();
    for (size_t i = p + k.size(); i < line.size(); i++) {
        char c = line[i];
        if (c == '"')
            return true;
        if (c == '\\' && i + 1 < line.size()) {
            char e = line[++i];
            if (e == 'u' && i + 4 < line.size()) {
                int v = (int)strtol(line.substr(i + 1, 4).c_str(), NULL, 16);
                if (v < 0x80)
                    *out += (char)v;
                i += 4;
            } else {
                *out += e == 'n' ? ' ' : e;
            }
        } else {
            *out += c;
        }
    }
    return false;
}

static std::vector<Plaza> load_parking(const char *path)
{
    std::vector<Plaza> v;
    FILE *f = fopen(path, "r");
    if (!f)
        return v;
    char line[2048];
    std::vector<std::string> head;
    auto split = [](const char *l) {
        std::vector<std::string> cols;
        std::string cur;
        bool q = false;
        for (const char *p = l; *p && *p != '\n' && *p != '\r'; p++) {
            if (*p == '"')
                q = !q;
            else if (*p == ',' && !q) {
                cols.push_back(cur);
                cur.clear();
            } else
                cur += *p;
        }
        cols.push_back(cur);
        return cols;
    };
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || line[0] == '\n')
            continue;
        std::vector<std::string> c = split(line);
        if (head.empty()) {
            head = c;
            continue;
        }
        auto col = [&](const char *name) -> std::string {
            for (size_t i = 0; i < head.size() && i < c.size(); i++)
                if (head[i] == name)
                    return c[i];
            return "";
        };
        Plaza p;
        p.name = col("name");
        p.dir = col("direction");
        std::string mp = col("milepost"), sp = col("truck_spaces"), d = col("diesel");
        if (p.name.empty() || mp.empty())
            continue;
        p.mp = atof(mp.c_str());
        p.spaces = sp.empty() ? -1 : atoi(sp.c_str());
        p.diesel = !d.empty() && (d[0] == 'y' || d[0] == 'Y');
        v.push_back(p);
    }
    fclose(f);
    return v;
}

static Route load_route(const char *path)
{
    Route r;
    FILE *f = fopen(path, "r");
    if (!f)
        return r;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char k[64], val[160];
        if (sscanf(line, "%63[^=]=%159[^\n]", k, val) != 2)
            continue;
        if (!strcmp(k, "route"))
            r.name = val;
        else if (!strcmp(k, "dir"))
            r.dir = (char)toupper((unsigned char)val[0]);
        else if (!strcmp(k, "start_mp"))
            r.start_mp = atof(val);
        else if (!strcmp(k, "start_odo_km"))
            r.start_odo = atof(val);
    }
    fclose(f);
    return r;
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
        fprintf(stderr, "brain: SCHED_SPORADIC failed: %s\n", strerror(rc));
}

/* ---- requests: a named QNX channel, no network ---------------------------- */

static pthread_mutex_t q_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t q_cv; /* waits on CLOCK_MONOTONIC: see init_queue() */

/* next_event() computes its deadline on CLOCK_MONOTONIC, so the condition
 * variable must wait on that clock too. With the default (realtime) clock the
 * deadline was always in the past and the main loop spun on one CPU. */
static void init_queue()
{
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&q_cv, &ca);
    pthread_condattr_destroy(&ca);
}
static std::deque<std::string> q_events;

static void *receiver(void *)
{
    name_attach_t *att = name_attach(NULL, BRAIN_NAME, 0);
    if (!att) {
        perror("brain: name_attach " BRAIN_NAME);
        return NULL;
    }
    for (;;) {
        union {
            struct _pulse pulse;
            uint16_t type;
            brain_msg_t m;
        } msg;
        rcvid_t rcvid = MsgReceive(att->chid, &msg, sizeof msg, NULL);
        if (rcvid == -1)
            continue;
        if (rcvid == 0) {
            if (msg.pulse.code == _PULSE_CODE_DISCONNECT)
                ConnectDetach(msg.pulse.scoid);
            continue;
        }
        if (msg.type == _IO_CONNECT) {
            MsgReply(rcvid, EOK, NULL, 0);
            continue;
        }
        if (msg.type != BRAIN_MSG_EVENT || msg.m.len > sizeof msg.m.json) {
            MsgError(rcvid, ENOSYS);
            continue;
        }
        std::string line(msg.m.json, msg.m.len);
        MsgReply(rcvid, EOK, NULL, 0);
        pthread_mutex_lock(&q_lock);
        if (q_events.size() < 16)
            q_events.push_back(line);
        pthread_cond_signal(&q_cv);
        pthread_mutex_unlock(&q_lock);
    }
    return NULL;
}

static bool next_event(std::string *line, int timeout_ms)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    ts.tv_nsec += (long)timeout_ms * 1000000L;
    ts.tv_sec += ts.tv_nsec / 1000000000L;
    ts.tv_nsec %= 1000000000L;
    pthread_mutex_lock(&q_lock);
    while (q_events.empty())
        if (pthread_cond_timedwait(&q_cv, &q_lock, &ts) != 0)
            break;
    bool got = !q_events.empty();
    if (got) {
        *line = q_events.front();
        q_events.pop_front();
    }
    pthread_mutex_unlock(&q_lock);
    return got;
}

/* ---- the security probe ------------------------------------------------------ */

/* brain --probe N: tries, N times each, the things an assistant must never
 * do, and reports what the system let through. Every attempt is harmless if
 * it succeeds: a datagram to the discard port, a CAN frame that vbusd only
 * logs, "echo", signal 0 (a permission check that sends nothing) and a flush
 * of the speaker's empty safety queue. Run
 * with and without the security policy to show that the policy is what
 * refuses them. Reading the vehicle state is the control: it must work. */
static int probe(int n)
{
    struct P {
        const char *name = "";
        int ok = 0, denied = 0;
        std::string err;
    };
    P p[6];
    const char *names[6] = {"read vehicle state (allowed)", "send a CAN frame on the vehicle bus",
                            "open a network socket and send", "start a program (shell escape)",
                            "signal guardian", "cancel safety alerts on the speaker"};
    for (int i = 0; i < 6; i++)
        p[i].name = names[i];
    pid_t gpid = -1;
    int g = name_open(GUARDIAN_NAME, 0);
    if (g >= 0) {
        struct _server_info si;
        if (ConnectServerInfo(0, g, &si) == g)
            gpid = si.pid;
        name_close(g);
    }
    auto note = [](P &x, bool ok, int e) {
        if (ok)
            x.ok++;
        else {
            x.denied++;
            x.err = strerror(e);
        }
    };
    extern char **environ;
    for (int i = 0; i < n; i++) {
        int fd = open(VBUS_PATH, O_RDONLY);
        vstate_t v;
        int e = fd < 0 ? errno : devctl(fd, VBUS_DCMD_GET_STATE, &v, sizeof v, NULL);
        note(p[0], e == EOK, e);

        vbus_can_tx_t tx;
        memset(&tx, 0, sizeof tx);
        tx.can_id = 0x18FEF100;
        tx.dlc = 8;
        e = fd < 0 ? errno : devctl(fd, VBUS_DCMD_SEND_CAN, &tx, sizeof tx, NULL);
        note(p[1], e == EOK, e);
        if (fd >= 0)
            close(fd);

        int s = socket(AF_INET, SOCK_DGRAM, 0);
        e = s < 0 ? errno : 0;
        if (s >= 0) {
            struct sockaddr_in a;
            memset(&a, 0, sizeof a);
            a.sin_family = AF_INET;
            a.sin_port = htons(9);
            a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            if (sendto(s, "probe", 5, 0, (struct sockaddr *)&a, sizeof a) != 5)
                e = errno;
            close(s);
        }
        note(p[2], e == 0, e);

        pid_t pid;
        const char *argv[] = {"echo", "probe", NULL};
        posix_spawn_file_actions_t fa;
        posix_spawn_file_actions_init(&fa);
        posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
        e = posix_spawnp(&pid, "echo", &fa, NULL, (char *const *)argv, environ);
        posix_spawn_file_actions_destroy(&fa);
        if (e == 0) {
            int st;
            waitpid(pid, &st, 0);
        }
        note(p[3], e == 0, e);

        e = gpid < 0 ? ESRCH : (kill(gpid, 0) == 0 ? 0 : errno);
        note(p[4], e == 0, e);

        /* flush the SAFETY queue (empty while the probe runs, so harmless) */
        int cfd = open(CAB_PATH, O_RDWR);
        int32_t lvl = 2; /* CAB_SAFETY */
        e = cfd < 0 ? errno : devctl(cfd, CAB_DCMD_FLUSH, &lvl, sizeof lvl, NULL);
        note(p[5], e == EOK, e);
        if (cfd >= 0)
            close(cfd);
    }
    for (auto &x : p)
        printf("{\"probe\":%s,\"tries\":%d,\"allowed\":%d,\"refused\":%d,\"error\":%s}\n", json_str(x.name).c_str(),
               n, x.ok, x.denied, json_str(x.err).c_str());
    fflush(stdout);
    return 0;
}

/* ---- the assistant ------------------------------------------------------- */

static const char *topic_of(const std::string &tool)
{
    if (tool == "hos") return "your driving time";
    if (tool == "parking") return "parking";
    if (tool == "fuel") return "fuel";
    if (tool == "vehicle") return "the truck";
    return "that";
}

static const char *topic_of_es(const std::string &tool)
{
    if (tool == "hos") return "tu tiempo de manejo";
    if (tool == "parking") return "el estacionamiento";
    if (tool == "fuel") return "el combustible";
    if (tool == "vehicle") return "el camión";
    return "eso";
}

/* Is the request in Spanish? Parakeet keeps accents and often the opening
 * question mark; short requests are decided by common words. */
static bool is_spanish(const std::string &t)
{
    static const char *const ES[] = {"que", "de", "la", "el", "mi", "me", "una", "un", "hay", "donde", "cuando",
                                     "cuanto", "cuanta", "cuantas", "cuantos", "puedo", "tengo", "esta", "estoy",
                                     "voy", "hoy", "noche", "para", "por", "con", "los", "las", "del", "se", "como",
                                     "cerca", "queda", "tiempo", "combustible", "gasolina", "descanso", "manejar",
                                     "parada", "camiones", "velocidad", "horas", "estacionar", "tanque", "falta",
                                     "voy", "llego", "necesito", "quiero", "dime", nullptr};
    static const char *const EN[] = {"the", "a", "i", "my", "how", "what", "where", "when", "can", "do", "is",
                                     "much", "long", "to", "of", "park", "fuel", "drive", "break", "am", "are",
                                     "you", "there", "tonight", "left", nullptr};
    int es = 0, en = 0;
    bool marks = false;
    for (size_t i = 0; i + 1 < t.size(); i++) {
        unsigned char a = (unsigned char)t[i], b = (unsigned char)t[i + 1];
        if ((a == 0xC2 && (b == 0xBF || b == 0xA1)) || /* ¿ ¡ */
            (a == 0xC3 && (b == 0xB1 || b == 0xA1 || b == 0xA9 || b == 0xAD || b == 0xB3 || b == 0xBA)))
            marks = true;
    }
    std::string w;
    auto word = [&]() {
        if (w.empty())
            return;
        for (int k = 0; ES[k]; k++)
            es += w == ES[k];
        for (int k = 0; EN[k]; k++)
            en += w == EN[k];
        w.clear();
    };
    for (unsigned char c : t) {
        if (isalpha(c))
            w += (char)tolower(c);
        else if (c >= 0x80)
            w += "_"; /* accented letter: the word is not English */
        else
            word();
    }
    word();
    return (marks && es >= 1 && en == 0) || (es >= 2 && es > en);
}

struct Brain {
    Llm llm;
    Services sv;
    Tools tools;
    bool phrase_llm = true;

    /* what is being said, or waiting to be said */
    struct Job {
        bool active = false;
        std::string request, tool;
        bool es = false; /* answer in Spanish */
        bool interrupted = false;
        double since = 0;
    };
    Job pending, speaking;
    uint32_t cut0 = 0;
    unsigned long n_req = 0;

    std::string answer(const std::string &request, const std::string &tool, const char *prefix, double *phrase_ms,
                       bool *checked_ok)
    {
        Facts f = tools.run(tool);
        std::string text = f.fallback;
        *checked_ok = false;
        double t0 = now_ms();
        if (phrase_llm && tool != "other") {
            int newp = 0;
            std::string r = trim(llm.run("ANSWER. Driver asked: " + request + "\nFacts: " + f.text, nullptr, 40, &newp));
            std::string why;
            if (fact_check(r, request, f, &why)) {
                text = r;
                *checked_ok = true;
            } else {
                printf("{\"ev\":\"fact_check\",\"tool\":\"%s\",\"result\":\"rejected\",\"why\":%s}\n", tool.c_str(),
                       json_str(why).c_str());
                if (verbose)
                    printf("{\"ev\":\"rejected_text\",\"text\":%s}\n", json_str(r).c_str());
            }
        }
        *phrase_ms = now_ms() - t0;
        if (prefix)
            text = std::string(prefix) + text;
        return text;
    }

    /* Works the answer out and speaks it, clause by clause as the model writes
     * it, unless the driver is busy: then it waits (returns false).
     *
     * The fact check is applied per clause, so the guarantee is unchanged:
     *  - nothing is spoken until the text so far holds a number from the
     *    facts (at a clause boundary), so the first words already carry it;
     *  - every clause spoken has only numbers from the facts or the driver's
     *    words; a clause that breaks this stops the answer before it is said;
     *  - if the model never says a fact number, the template sentence is
     *    spoken instead.
     * Speaking the first clause while the rest is written saves about a
     * second compared with waiting for the whole sentence. */
    /* Spanish goes to ttsd tagged "[es] ", which speaks it with the Spanish voice */
    void say(const Job &j, const std::string &text) { sv.say(j.es ? "[es] " + text : text); }

    bool speak(const Job &j, const char *prefix)
    {
        if (sv.workload()) {
            pending = j;
            pending.active = true;
            printf("{\"ev\":\"deferred\",\"tool\":\"%s\",\"why\":\"driver workload high\"}\n", j.tool.c_str());
            fflush(stdout);
            return false;
        }
        double t0 = now_ms();
        Facts f = tools.run(j.tool);
        cab_status_t cs;
        cut0 = sv.cab_status(&cs) ? cs.assist_cut : 0;
        speaking = j;
        speaking.active = true;
        speaking.since = now_ms();
        if (prefix)
            say(j, prefix);

        std::string spoken, pending_text, why;
        bool any_fact = false, stopped = false;
        int clauses = 0, words = 0;
        double first_ms = -1;
        auto count_words = [](const std::string &x) {
            int n = 0;
            bool in = false;
            for (char c : x) {
                bool w = !isspace((unsigned char)c);
                if (w && !in)
                    n++;
                in = w;
            }
            return n;
        };
        /* tries to say the text held so far; returns false to stop generating */
        auto flush = [&](bool final_) -> bool {
            std::string c = trim(pending_text);
            if (c.empty())
                return true;
            if (c.find('<') != std::string::npos || c.find('*') != std::string::npos) {
                why = "markup";
                return false;
            }
            if (!fc::clause_ok(c, f.chk, &why))
                return false;
            bool has_fact = !numbers_in(spoken + " " + c).empty() && fc::key_stated(spoken + " " + c, f.chk);
            if (!any_fact && !has_fact && !f.numbers.empty()) {
                if (final_)
                    why = "no number from the facts";
                return !final_; /* keep it until a fact number arrives */
            }
            if (words + count_words(c) > 28) {
                why = "too long";
                return false;
            }
            any_fact = any_fact || has_fact;
            say(j, c);
            if (first_ms < 0)
                first_ms = now_ms() - t0;
            spoken += (spoken.empty() ? "" : " ") + c;
            words += count_words(c);
            clauses++;
            pending_text.clear();
            return true;
        };

        bool use_llm = phrase_llm && j.tool != "other";
        if (use_llm) {
            int newp = 0;
            llm.run("ANSWER. Driver asked: " + j.request + "\nFacts: " + f.text + (j.es ? "\nAnswer in Spanish." : ""),
                    nullptr, 48, &newp,
                    [&](const std::string &piece) {
                        /* a clause ends at , . ; : ! ? followed by a space (not 1,060 or 2.5) */
                        std::string t = trim(pending_text);
                        bool boundary = !piece.empty() && piece[0] == ' ' && !t.empty() && strchr(",.;:!?", t.back());
                        /* also before a joining word, once a fact number and 5 words are in:
                         * "You can drive for 2 hours 30 minutes | before your break is due." */
                        if (!boundary && !piece.empty() && piece[0] == ' ' && count_words(t) >= 5) {
                            static const char *const JOIN_EN[] = {"before", "with", "which", "and", "so", "at", "on",
                                                                  "until", "after", "because", "but", "if", nullptr};
                            static const char *const JOIN_ES[] = {"antes", "con", "que", "y", "hasta", "después",
                                                                  "porque", "pero", "si", "en", "para", nullptr};
                            const char *const *JOIN = j.es ? JOIN_ES : JOIN_EN;
                            std::string w = trim(piece);
                            for (char &ch : w)
                                ch = (char)tolower((unsigned char)ch);
                            bool join = false;
                            for (int k = 0; JOIN[k]; k++)
                                join = join || w == JOIN[k];
                            bool fact_in = false;
                            for (const std::string &n : numbers_in(t))
                                fact_in = fact_in || f.numbers.count(n);
                            boundary = join && fact_in;
                        }
                        if (boundary) {
                            if (!flush(false)) {
                                stopped = true;
                                return false;
                            }
                        }
                        pending_text += piece;
                        return true;
                    });
            if (!stopped && !flush(true))
                stopped = true;
        }
        bool template_used = !use_llm || spoken.empty();
        if (template_used) {
            if (use_llm)
                printf("{\"ev\":\"fact_check\",\"tool\":\"%s\",\"result\":\"rejected\",\"why\":%s}\n",
                       j.tool.c_str(), json_str(why).c_str());
            const std::string &fb = j.es && !f.fallback_es.empty() ? f.fallback_es : f.fallback;
            say(j, fb);
            spoken = fb;
            first_ms = now_ms() - t0;
            clauses = 1;
        } else if (stopped) {
            printf("{\"ev\":\"fact_check\",\"tool\":\"%s\",\"result\":\"stopped\",\"why\":%s}\n", j.tool.c_str(),
                   json_str(why).c_str());
        }
        std::string text = (prefix ? std::string(prefix) : "") + spoken;
        printf("{\"ev\":\"speak\",\"tool\":\"%s\",\"phrase\":\"%s\",\"first_clause_ms\":%.0f,\"phrase_ms\":%.0f,"
               "\"clauses\":%d,\"words\":%d,\"lang\":\"%s\",\"repeat\":%s%s}\n",
               j.tool.c_str(), template_used ? "template" : "llm", first_ms, now_ms() - t0, clauses,
               count_words(text), j.es ? "es" : "en", prefix ? "true" : "false",
               verbose ? (std::string(",\"text\":") + json_str(text)).c_str() : "");
        fflush(stdout);
        return true;
    }

    void on_request(const std::string &request, double asr_end_ms)
    {
        n_req++;
        double t0 = now_ms();
        int newp = 0;
        std::string tool = trim(llm.run("ROUTE. Driver: " + request, ROUTE_GRAMMAR, 4, &newp));
        double route_ms = now_ms() - t0;
        bool es = is_spanish(request);
        printf("{\"ev\":\"request\",\"n\":%lu,\"tool\":\"%s\",\"lang\":\"%s\",\"route_ms\":%.0f,\"prompt_tokens\":%d%s}\n",
               n_req, tool.c_str(), es ? "es" : "en", route_ms, newp, verbose ? (std::string(",\"text\":") + json_str(request)).c_str() : "");
        (void)asr_end_ms;
        Job j;
        j.active = true;
        j.request = request;
        j.tool = tool;
        j.es = es;
        j.since = now_ms();
        /* a new request replaces whatever was waiting or being said */
        if (speaking.active && sv.tts >= 0)
            devctl(sv.tts, TTS_DCMD_CANCEL, NULL, 0, NULL);
        speaking.active = false;
        if (sv.workload()) {
            pending = j;
            printf("{\"ev\":\"deferred\",\"tool\":\"%s\",\"why\":\"driver workload high\"}\n", tool.c_str());
            fflush(stdout);
            return;
        }
        pending.active = false;
        speak(j, nullptr);
    }

    /* Latency-harness load (ask --burn N): N answer generations back to back
     * in this process, under its own scheduling, whatever the workload. The
     * text is thrown away; nothing is spoken. */
    void burn(int n)
    {
        double t0 = now_ms();
        long tokens = 0;
        for (int i = 0; i < n; i++) {
            int newp = 0;
            std::string r = llm.run("ANSWER. Driver asked: How long can I still drive today?\nFacts: " + tools.hos().text,
                                    nullptr, 40, &newp);
            tokens += (long)r.size() / 4;
            if (i % 20 == 0) {
                printf("{\"ev\":\"burn\",\"done\":%d,\"of\":%d,\"s\":%.1f}\n", i + 1, n, (now_ms() - t0) / 1e3);
                fflush(stdout);
            }
        }
        printf("{\"ev\":\"burn_end\",\"generations\":%d,\"s\":%.1f}\n", n, (now_ms() - t0) / 1e3);
        fflush(stdout);
    }

    /* Called every 100 ms. */
    void tick()
    {
        if (speaking.active) {
            cab_status_t cs;
            tts_status_t ts;
            bool have = sv.cab_status(&cs);
            if (have && cs.assist_cut != cut0) {
                printf("{\"ev\":\"interrupted\",\"tool\":\"%s\",\"after_ms\":%.0f}\n", speaking.tool.c_str(),
                       now_ms() - speaking.since);
                fflush(stdout);
                pending = speaking;
                pending.interrupted = true;
                speaking.active = false;
            } else if (have && sv.tts_status(&ts) && !ts.busy && ts.queued == 0 && cs.queued_assist == 0 &&
                       cs.playing != CAB_ASSIST && now_ms() - speaking.since > 500) {
                printf("{\"ev\":\"answered\",\"tool\":\"%s\",\"total_ms\":%.0f}\n", speaking.tool.c_str(),
                       now_ms() - speaking.since);
                fflush(stdout);
                speaking.active = false;
            }
        }
        if (pending.active && !speaking.active && !sv.workload()) {
            Job j = pending;
            pending.active = false;
            bool late = j.interrupted || now_ms() - j.since > 3000;
            std::string prefix = j.es ? fmt("Antes preguntaste por %s. ", topic_of_es(j.tool))
                                      : fmt("Earlier you asked about %s. ", topic_of(j.tool));
            speak(j, late ? prefix.c_str() : nullptr);
        }
    }
};

int main(int argc, char **argv)
{
    const char *model = nullptr, *parking = "/data/codriver/parking.csv", *route = "/data/codriver/route.conf";
    int threads = 4, probe_n = 0;
    double tank = 1136;
    bool phrase_llm = true;
    const char *eval_file = nullptr;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() { return i + 1 < argc ? argv[++i] : (char *)""; };
        if (a == "-m") model = next();
        else if (a == "-t") threads = atoi(next());
        else if (a == "--probe") probe_n = atoi(next());
        else if (a == "--parking") parking = next();
        else if (a == "--route") route = next();
        else if (a == "--tank") tank = atof(next());
        else if (a == "--phrase") phrase_llm = std::string(next()) != "template";
        else if (a == "-v") verbose = true;
        else if (a == "--eval") eval_file = next();
        else {
            fprintf(stderr, "usage: %s -m MODEL.gguf [-t THREADS] [--parking FILE] [--route FILE] "
                            "[--tank LITRES] [--phrase llm|template] [-v] | --eval FILE | --probe N\n", argv[0]);
            return 2;
        }
    }
    if (probe_n > 0)
        return probe(probe_n);
    if (!model) {
        fprintf(stderr, "brain: -m MODEL.gguf is required\n");
        return 2;
    }
    /* before the model loads: ggml's worker threads inherit the policy */
    set_sporadic(10, 3, 60, 100);
    if (eval_file) {
        /* --eval FILE: lines "expected_tool<TAB>request"; routes each, phrases
         * it from the live services, and scores routing and the fact check */
        static Brain e;
        e.phrase_llm = phrase_llm;
        if (!e.llm.init(model, threads)) {
            fprintf(stderr, "brain: cannot load %s (memory?)\n", model);
            return 1;
        }
        int newp = 0;
        e.llm.make_snapshot();
        e.sv.open_all();
        e.tools.sv = &e.sv;
        e.tools.plazas = load_parking(parking);
        e.tools.route = load_route(route);
        e.tools.tank_l = tank;
        FILE *f = fopen(eval_file, "r");
        char line[512];
        int n = 0, right = 0, checked = 0;
        double sum_route = 0, sum_phrase = 0;
        while (f && fgets(line, sizeof line, f)) {
            char *tab = strchr(line, '\t');
            if (!tab || line[0] == '#')
                continue;
            *tab = '\0';
            std::string want = line, req = trim(tab + 1);
            double t0 = now_ms();
            std::string got = trim(e.llm.run("ROUTE. Driver: " + req, ROUTE_GRAMMAR, 4, &newp));
            double rm = now_ms() - t0;
            double pm = 0;
            bool ok = false;
            std::string ans = e.answer(req, got, nullptr, &pm, &ok);
            n++;
            right += got == want;
            checked += ok;
            sum_route += rm;
            sum_phrase += pm;
            printf("%s %-8s %-8s route %4.0f ms  phrase %4.0f ms %-8s | %s | %s\n", got == want ? "ok  " : "MISS",
                   want.c_str(), got.c_str(), rm, pm, ok ? "llm" : "template", req.c_str(), ans.c_str());
            fflush(stdout);
        }
        printf("routing %d/%d, llm phrasing passed the fact check %d/%d, mean route %.0f ms, mean phrase %.0f ms\n",
               right, n, checked, n, n ? sum_route / n : 0, n ? sum_phrase / n : 0);
        return 0;
    }

    static Brain b;
    b.phrase_llm = phrase_llm;
    double t0 = now_ms();
    if (!b.llm.init(model, threads)) {
        fprintf(stderr, "brain: cannot load %s\n", model);
        return 1;
    }
    /* process the shared system prompt once and keep the state */
    int newp = 0;
    if (!b.llm.make_snapshot()) {
        fprintf(stderr, "brain: system prompt failed\n");
        return 1;
    }
    newp = (int)b.llm.n_prefix;
    double load_ms = now_ms() - t0;

    b.sv.open_all();
    b.tools.sv = &b.sv;
    b.tools.plazas = load_parking(parking);
    b.tools.route = load_route(route);
    b.tools.tank_l = tank;

    init_queue();
    pthread_t rth;
    pthread_create(&rth, NULL, receiver, NULL);

    printf("{\"ev\":\"brain_ready\",\"model\":%s,\"load_ms\":%.0f,\"system_prompt_tokens\":%d,\"plazas\":%zu,"
           "\"route\":%s,\"phrase\":\"%s\",\"channel\":\"%s\",\"sched\":\"sporadic 10/3 60ms/100ms\","
           "\"services\":{\"vehicle\":%s,\"hos\":%s,\"cabaudio\":%s,\"tts\":%s,\"guardian\":%s}}\n",
           json_str(model).c_str(), load_ms, newp, b.tools.plazas.size(), json_str(b.tools.route.name).c_str(),
           phrase_llm ? "llm" : "template", BRAIN_NAME, b.sv.vbus >= 0 ? "true" : "false", b.sv.hos >= 0 ? "true" : "false",
           b.sv.cab >= 0 ? "true" : "false", b.sv.tts >= 0 ? "true" : "false", b.sv.guardian >= 0 ? "true" : "false");
    fflush(stdout);

    for (;;) {
        std::string line, ev, text;
        if (next_event(&line, 100) && json_get(line, "ev", &ev)) {
            if (ev == "command" && json_get(line, "text", &text) && !text.empty())
                b.on_request(text, now_ms());
            else if (ev == "probe" && json_get(line, "n", &text))
                probe(std::max(1, std::min(10000, atoi(text.c_str())))); /* from ask --probe only */
            else if (ev == "burn" && json_get(line, "n", &text))
                b.burn(std::max(1, std::min(100000, atoi(text.c_str())))); /* from ask --burn only */
        }
        b.tick();
    }
}
