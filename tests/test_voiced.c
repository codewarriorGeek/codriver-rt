/* Host tests for the voiced logic that does not need the models: the wake
 * word on the transcript, and utterance endpointing from VAD probabilities. */
#include <stdio.h>
#include <math.h>
#include <string.h>

#include "../src/voiced/endpoint.h"
#include "../src/voiced/wake.h"
#include "../src/voiced/hpf.h"

static int failures;

#define CHECK(cond)                                                  \
    do {                                                             \
        if (!(cond)) {                                               \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                              \
        }                                                            \
    } while (0)

/* Returns the request, or NULL when there is no wake. */
static const char *cmd_of(const char *text)
{
    static char req[256];
    return wake_match(text, req, sizeof req) ? req : NULL;
}

static void test_wake(void)
{
    const char *c;
    /* greeting first; spellings Parakeet produced on QNX
     * (docs/evidence/G3-voiced/wake_loomy.txt) */
    c = cmd_of("Hey Lumi, how many hours can I still drive today?");
    CHECK(c && !strcmp(c, "how many hours can I still drive today?"));
    c = cmd_of("Okay, Loomy, where can I park tonight?");
    CHECK(c && !strcmp(c, "where can I park tonight?"));
    c = cmd_of("Okay Loumi, where can I park tonight?");
    CHECK(c && !strcmp(c, "where can I park tonight?"));
    c = cmd_of("Okay Loomie, where can I park tonight?");
    CHECK(c && !strcmp(c, "where can I park tonight?"));
    c = cmd_of("hi lumie. what's my fuel range?");
    CHECK(c && !strcmp(c, "what's my fuel range?"));
    c = cmd_of("  OK, Loomi!  Weather ahead?");
    CHECK(c && !strcmp(c, "Weather ahead?"));

    /* the wake phrase alone: an empty request */
    c = cmd_of("Hey, Lumi.");
    CHECK(c && *c == '\0');
    c = cmd_of("Hey Lumi");
    CHECK(c && *c == '\0');
    c = cmd_of("Hey hey Lumi, where am I?");
    CHECK(c && !strcmp(c, "where am I?"));
}

static void test_wake_by_name(void)
{
    const char *c;
    /* the name alone, first */
    c = cmd_of("Lumi, what is my fuel range?");
    CHECK(c && !strcmp(c, "what is my fuel range?"));
    c = cmd_of("Lumi what is my fuel range?");
    CHECK(c && !strcmp(c, "what is my fuel range?"));
    c = cmd_of("Lumi.");
    CHECK(c && *c == '\0');
    c = cmd_of("Loomy?");
    CHECK(c && *c == '\0');

    /* the name last: the request is the words before it */
    c = cmd_of("Where can I park tonight, Lumi?");
    CHECK(c && !strcmp(c, "Where can I park tonight?"));
    c = cmd_of("How many hours do I have left, Loomy.");
    CHECK(c && !strcmp(c, "How many hours do I have left."));
    c = cmd_of("Man, this traffic. Where can I park, Lumi?");
    CHECK(c && !strcmp(c, "Where can I park?"));
    /* the comma before a name ending a question is often dropped
     * (docs/evidence/G6-brain/spanish_requests.txt) */
    c = cmd_of("¿A qué velocidad voy Lumi?");
    CHECK(c && !strcmp(c, "A qué velocidad voy?"));
    c = cmd_of("Where can I park tonight Lumi?");
    CHECK(c && !strcmp(c, "Where can I park tonight?"));
    /* spellings heard in cab noise, set off by punctuation */
    c = cmd_of("Where can I park tonight, Luna?");
    CHECK(c && !strcmp(c, "Where can I park tonight?"));
    c = cmd_of("Looney, how long until my break?");
    CHECK(c && !strcmp(c, "how long until my break?"));
    c = cmd_of("Looney.");
    CHECK(c && *c == '\0');

    /* the name in the middle, set off as a call */
    c = cmd_of("Man, this traffic. Lumi, how long until my break?");
    CHECK(c && !strcmp(c, "how long until my break?"));
    c = cmd_of("Okay so Lumi, where is the next rest area?");
    CHECK(c && !strcmp(c, "where is the next rest area?"));
    c = cmd_of("Well, Lumi, is it going to rain?");
    CHECK(c && !strcmp(c, "is it going to rain?"));

    /* a call after a full stop stands alone: no request from the sentence before */
    c = cmd_of("This traffic is crazy. Lumi.");
    CHECK(c && *c == '\0');
}

static void test_no_wake(void)
{
    /* sound-alikes, all transcribed on QNX from Trevor clips */
    CHECK(cmd_of("Hey Louie, over here.") == NULL);
    CHECK(cmd_of("Hey Louis, over here.") == NULL);
    CHECK(cmd_of("This cab is really roomy.") == NULL);
    CHECK(cmd_of("Hey you, me first.") == NULL);
    CHECK(cmd_of("Hey, look at me.") == NULL);
    CHECK(cmd_of("Halo me.") == NULL);
    /* talking about Loomy is not calling it */
    CHECK(cmd_of("Tell Lumi hello.") == NULL);
    CHECK(cmd_of("I asked Lumi earlier about parking.") == NULL);
    CHECK(cmd_of("Lumi is pretty smart for a truck.") == NULL);
    CHECK(cmd_of("Lumi said the stop was full.") == NULL);
    CHECK(cmd_of("My daughter named her doll Lumi.") == NULL);
    CHECK(cmd_of("Lumi's voice is nice.") == NULL);
    CHECK(cmd_of("Hey there Lumi") == NULL);
    /* a question about Loomy, with the name as its object */
    CHECK(cmd_of("Have you met Lumi?") == NULL);
    CHECK(cmd_of("Did you ask Lumi?") == NULL);
    CHECK(cmd_of("Who made Lumi?") == NULL);
    CHECK(cmd_of("¿Conoces a Lumi?") == NULL);
    CHECK(cmd_of("Looney Tunes is on.") == NULL);
    CHECK(cmd_of("That guy is looney.") == NULL);
    CHECK(cmd_of("Luna is pretty smart.") == NULL);
    /* a mention is not a follow-up request after a bare "Loomy" (voiced) */
    CHECK(wake_mentions("Loumi is pretty smart for a truck.") == 1);
    CHECK(wake_mentions("where can I park tonight?") == 0);
    CHECK(wake_mentions("This cab is really roomy.") == 0);
    /* the old wake word is gone */
    CHECK(cmd_of("Hey Co-Driver, how long can I drive?") == NULL);
    CHECK(cmd_of("") == NULL);
    CHECK(cmd_of("...!?") == NULL);
}

/* Gain of the high-pass filter for a sine at f Hz, in dB (steady state). */
static double hpf_gain_db(float cutoff, double f)
{
    hpf_t h;
    hpf_init(&h, cutoff, 16000.0f);
    double in = 0, out = 0;
    for (int i = 0; i < 32000; i++) {
        float x = (float)sin(2 * 3.14159265358979323846 * f * i / 16000.0);
        float y = hpf_run(&h, x);
        if (i >= 16000) {
            in += (double)x * x;
            out += (double)y * y;
        }
    }
    return 10 * log10(out / in);
}

static void test_hpf(void)
{
    /* rumble is cut, the voice band passes */
    CHECK(hpf_gain_db(200, 50) < -40);
    CHECK(hpf_gain_db(200, 100) < -20);
    CHECK(fabs(hpf_gain_db(200, 200) + 3.0) < 0.5);   /* -3 dB at the cutoff */
    CHECK(fabs(hpf_gain_db(200, 1000)) < 0.1);
    CHECK(fabs(hpf_gain_db(200, 4000)) < 0.1);
    /* off: unchanged */
    hpf_t h;
    hpf_init(&h, 0, 16000.0f);
    CHECK(hpf_run(&h, 0.25f) == 0.25f);
}

/* Pushes n frames of probability p; returns the last non-NONE event. */
static ep_event_t push_n(ep_t *ep, float p, int n)
{
    ep_event_t last = EP_NONE;
    for (int i = 0; i < n; i++) {
        ep_event_t e = ep_push(ep, p);
        if (e != EP_NONE)
            last = e;
    }
    return last;
}

static void test_endpoint_basic(void)
{
    ep_t ep;
    ep_init(&ep, ep_default_params());

    CHECK(push_n(&ep, 0.05f, 40) == EP_NONE);  /* silence frames 0..39 */
    CHECK(push_n(&ep, 0.9f, 2) == EP_NONE);    /* 2 frames: not yet */
    CHECK(ep_push(&ep, 0.9f) == EP_START);     /* 3rd frame: frame 42 */
    CHECK(ep.begin == 40 - 10);                /* first speech 40, preroll 10 */
    CHECK(push_n(&ep, 0.8f, 47) == EP_NONE);   /* speech to frame 89 */

    /* 18 quiet frames: still inside the hangover */
    CHECK(push_n(&ep, 0.1f, 18) == EP_NONE);
    CHECK(ep_push(&ep, 0.1f) == EP_END);       /* 19th */
    CHECK(ep.end == 89 + 1 + 6);               /* last speech 89, tail 6 */
}

static void test_endpoint_pause_and_hysteresis(void)
{
    ep_t ep;
    ep_init(&ep, ep_default_params());
    push_n(&ep, 0.9f, 20);                     /* start */
    CHECK(ep.active);
    CHECK(push_n(&ep, 0.1f, 10) == EP_NONE);   /* 320 ms pause: kept */
    CHECK(push_n(&ep, 0.4f, 30) == EP_NONE);   /* between p_off and p_on: speech */
    CHECK(ep.active);
    CHECK(push_n(&ep, 0.1f, 19) == EP_END);
    CHECK(ep.end == 59 + 1 + 6);

    /* 0.4 alone never starts an utterance (below p_on) */
    ep_init(&ep, ep_default_params());
    CHECK(push_n(&ep, 0.4f, 100) == EP_NONE && !ep.active);
}

static void test_endpoint_drop_max_flush(void)
{
    ep_t ep;
    ep_init(&ep, ep_default_params());
    push_n(&ep, 0.9f, 4);                      /* 4 frames < min_speech 8 */
    CHECK(push_n(&ep, 0.0f, 19) == EP_DROP);

    /* a run that never pauses is cut at max_frames */
    ep_init(&ep, ep_default_params());
    ep_event_t last = EP_NONE;
    int n = 0;
    while (last != EP_END && n < 1000) {
        last = ep_push(&ep, 0.9f);
        n++;
    }
    CHECK(last == EP_END);
    CHECK(ep.end - ep.begin <= ep.p.max_frames);
    CHECK(n == ep.p.max_frames);               /* begin 0: no room for preroll */

    /* end of stream inside speech */
    ep_init(&ep, ep_default_params());
    push_n(&ep, 0.0f, 5);
    push_n(&ep, 0.9f, 30);
    CHECK(ep_flush(&ep) == EP_END);
    CHECK(ep.end == 35);                       /* clamped to the frames seen */
    CHECK(ep_flush(&ep) == EP_NONE);
}

int main(void)
{
    struct { const char *name; void (*fn)(void); } T[] = {
        {"wake word variants", test_wake},
        {"wake by name alone, anywhere", test_wake_by_name},
        {"no false wake", test_no_wake},
        {"high-pass filter for cab rumble", test_hpf},
        {"endpoint start/end/preroll/tail", test_endpoint_basic},
        {"endpoint pause and hysteresis", test_endpoint_pause_and_hysteresis},
        {"endpoint drop, max length, flush", test_endpoint_drop_max_flush},
    };
    int n = (int)(sizeof T / sizeof T[0]);
    for (int i = 0; i < n; i++) {
        int before = failures;
        T[i].fn();
        printf("%s %s\n", failures == before ? "ok  " : "FAIL", T[i].name);
    }
    printf("%d tests, %d failed checks\n", n, failures);
    return failures != 0;
}
