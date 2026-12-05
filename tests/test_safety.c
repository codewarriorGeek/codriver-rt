/* Host tests for the safety path logic: vehicle state merge (vbusd), hazard
 * rules (guardian), speaker arbitration (cabaudio) and the WAV reader. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/audio/wav.h"
#include "../src/cabaudio/arbiter.h"
#include "../src/guardian/hazard.h"
#include "../src/vbus/vstate.h"

static int failures;

#define CHECK(cond)                                                  \
    do {                                                             \
        if (!(cond)) {                                               \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                              \
        }                                                            \
    } while (0)

#define MS 1000000ull

/* One CAN packet carrying pgn with the given signals. */
static vbus_pkt_t can_pkt(uint32_t seq, uint32_t pgn, const j1939_signals_t *s)
{
    vbus_pkt_t p;
    memset(&p, 0, sizeof p);
    p.type = VBUS_PKT_CAN;
    p.seq = seq;
    p.t_us = 1000 * (int64_t)seq;
    p.can_id = j1939_can_id(6, pgn, 0x00);
    p.dlc = 8;
    j1939_encode(pgn, s, p.data);
    return p;
}

/* Drives v to speed, lead vehicle at lead_m and lead_kmh, at rx_ns. */
static void drive(vstate_t *v, uint32_t *seq, double speed, double lead_kmh, double lead_m,
                  double accel, double brake, uint64_t rx_ns)
{
    j1939_signals_t s;
    memset(&s, 0, sizeof s);
    s.valid = J1939_SIG_SPEED;
    s.speed_kmh = speed;
    vbus_pkt_t p = can_pkt((*seq)++, J1939_PGN_CCVS1, &s);
    vstate_apply(v, &p, rx_ns);
    s.valid = J1939_SIG_LEAD_SPEED | J1939_SIG_LEAD_DIST;
    s.lead_kmh = lead_kmh;
    s.lead_m = lead_m;
    p = can_pkt((*seq)++, J1939_PGN_ACC1, &s);
    vstate_apply(v, &p, rx_ns);
    s.valid = J1939_SIG_ACCEL;
    s.accel_mps2 = accel;
    p = can_pkt((*seq)++, J1939_PGN_VDC2, &s);
    vstate_apply(v, &p, rx_ns);
    s.valid = J1939_SIG_BRAKE;
    s.brake_pct = brake;
    p = can_pkt((*seq)++, J1939_PGN_EBC1, &s);
    vstate_apply(v, &p, rx_ns);
}

static void test_vstate(void)
{
    vstate_t v;
    memset(&v, 0, sizeof v);
    uint32_t seq = 0;
    drive(&v, &seq, 100, 40, 30, 0, 0, 5 * MS);
    CHECK(v.frames == 4);
    CHECK(v.rx_ns == 5 * MS);
    CHECK(v.lead_valid);
    CHECK(v.speed_kmh > 99.9 && v.speed_kmh < 100.1);
    double ttc = vstate_ttc(&v); /* 30 m at 60 km/h closing = 1.8 s */
    CHECK(ttc > 1.79 && ttc < 1.81);

    /* lead pulling away: no TTC */
    drive(&v, &seq, 80, 90, 30, 0, 0, 6 * MS);
    CHECK(vstate_ttc(&v) < 0);

    /* duty and marks do not count as vehicle frames */
    vbus_pkt_t p;
    memset(&p, 0, sizeof p);
    p.type = VBUS_PKT_DUTY;
    p.seq = seq++;
    p.duty = 3;
    CHECK(vstate_apply(&v, &p, 7 * MS) == 0);
    CHECK(v.duty == 3 && v.duty_changes == 1 && v.rx_ns == 6 * MS);
    CHECK(v.n_duty_log == 1 && v.duty_log[0].duty == 3);
    /* the same status again is not a change; 40 changes keep the last 32 */
    vstate_apply(&v, &p, 7 * MS);
    CHECK(v.duty_changes == 1);
    for (int i = 0; i < 40; i++) {
        p.seq = seq++;
        p.t_us = 1000 + i;
        p.duty = (uint8_t)(i % 2 ? 2 : 0);
        vstate_apply(&v, &p, 7 * MS);
    }
    CHECK(v.duty_changes == 41 && v.n_duty_log == VSTATE_DUTY_LOG);
    CHECK(v.duty_log[VSTATE_DUTY_LOG - 1].t_us == 1039 && v.duty_log[0].t_us == 1008);

    /* odometer, fuel level and fuel economy */
    j1939_signals_t f;
    memset(&f, 0, sizeof f);
    f.valid = J1939_SIG_FUEL;
    f.fuel_pct = 58.4;
    vbus_pkt_t q = can_pkt(seq++, J1939_PGN_DD, &f);
    CHECK(vstate_apply(&v, &q, 8 * MS) == 1);
    CHECK(v.fuel_pct > 58.3 && v.fuel_pct < 58.5);

    /* sequence 0 is a simulator restart */
    p.type = VBUS_PKT_MARK;
    p.seq = 0;
    vstate_apply(&v, &p, 8 * MS);
    CHECK(v.frames == 0 && v.marks == 1 && v.duty_changes == 0);
}

static void test_fcw(void)
{
    hz_t h;
    hz_init(&h, hz_default_params());
    vstate_t v;
    memset(&v, 0, sizeof v);
    uint32_t seq = 0;
    uint64_t t = 1000 * MS;

    drive(&v, &seq, 100, 100, 80, 0, 0, t);
    CHECK(hz_step(&h, &v, t) == 0);

    /* TTC 3.0 s: not yet */
    drive(&v, &seq, 100, 40, 50, 0, 0, t += 10 * MS);
    CHECK((hz_step(&h, &v, t) & HZ_FCW_ON) == 0);
    /* TTC 2.4 s: alert, and workload goes high with it */
    drive(&v, &seq, 100, 40, 40, 0, 0, t += 10 * MS);
    int e = hz_step(&h, &v, t);
    CHECK(e & HZ_FCW_ON);
    CHECK(e & HZ_WORKLOAD_HIGH);
    /* still dangerous: no second alert */
    drive(&v, &seq, 100, 40, 30, 0, 0, t += 10 * MS);
    CHECK((hz_step(&h, &v, t) & HZ_FCW_ON) == 0);
    /* between on and off: stays active */
    drive(&v, &seq, 60, 40, 19, 0, 0, t += 10 * MS); /* 3.4 s */
    CHECK(hz_step(&h, &v, t) == 0 && h.fcw);
    /* gap opening: clears */
    drive(&v, &seq, 50, 60, 20, 0, 0, t += 10 * MS);
    CHECK(hz_step(&h, &v, t) & HZ_FCW_OFF);
    /* danger again within rearm_s: no alert */
    drive(&v, &seq, 100, 40, 30, 0, 0, t += 1000 * MS);
    CHECK((hz_step(&h, &v, t) & HZ_FCW_ON) == 0);
    /* after rearm_s: alert again */
    drive(&v, &seq, 100, 40, 30, 0, 0, t += 2100 * MS);
    CHECK(hz_step(&h, &v, t) & HZ_FCW_ON);
    CHECK(h.n_fcw == 2);

    /* too slow for FCW (yard) */
    hz_init(&h, hz_default_params());
    drive(&v, &seq, 15, 0.5, 5, 0, 0, t += 10 * MS);
    CHECK((hz_step(&h, &v, t) & HZ_FCW_ON) == 0);
}

static void test_workload_and_stale(void)
{
    hz_t h;
    hz_init(&h, hz_default_params());
    vstate_t v;
    memset(&v, 0, sizeof v);
    uint32_t seq = 0;
    uint64_t t = 1000 * MS;

    drive(&v, &seq, 90, 90, 80, 0, 0, t);
    CHECK(hz_step(&h, &v, t) == 0);
    drive(&v, &seq, 85, 90, 80, -3.0, 40, t += 10 * MS);
    CHECK(hz_step(&h, &v, t) & HZ_WORKLOAD_HIGH);
    drive(&v, &seq, 80, 90, 80, 0, 0, t += 4000 * MS);
    CHECK(hz_step(&h, &v, t) == 0 && h.workload); /* held for hold_s */
    drive(&v, &seq, 80, 90, 80, 0, 0, t += 1100 * MS);
    CHECK(hz_step(&h, &v, t) & HZ_WORKLOAD_LOW);

    /* no frames for 600 ms: stale, and no FCW from old data */
    CHECK(hz_step(&h, &v, t + 600 * MS) & HZ_STALE_ON);
    drive(&v, &seq, 100, 40, 30, 0, 0, t += 700 * MS);
    int e = hz_step(&h, &v, t);
    CHECK(e & HZ_STALE_OFF);
    CHECK(e & HZ_FCW_ON);
}

static int16_t A[100], B[100], C[1000];

static void test_arbiter(void)
{
    for (int i = 0; i < 100; i++) {
        A[i] = 1;
        B[i] = 2;
    }
    for (int i = 0; i < 1000; i++)
        C[i] = 3;
    cab_arb_t a;
    arb_init(&a);
    int16_t out[40];
    cab_chunk_t ci;

    arb_next(&a, out, 40, &ci);
    CHECK(ci.level == -1 && ci.audio == 0 && out[0] == 0);

    /* an assist reply made of two writes plays without a gap */
    CHECK(arb_push(&a, CAB_ASSIST, C, 50, 0, 0, "reply") == 0);
    CHECK(arb_push(&a, CAB_ASSIST, C + 50, 950, 0, 0, NULL) == 0);
    arb_next(&a, out, 40, &ci);
    CHECK(ci.level == CAB_ASSIST && ci.seg_start && !strcmp(ci.name, "reply"));
    arb_next(&a, out, 40, &ci); /* crosses the segment boundary at 50 */
    CHECK(ci.level == CAB_ASSIST && ci.audio == 40 && out[39] == 3);

    /* a safety alert cuts the reply and drops the rest of it */
    CHECK(arb_push(&a, CAB_SAFETY, A, 100, 0, 777, "fcw") == 1);
    arb_next(&a, out, 40, &ci);
    CHECK(ci.level == CAB_SAFETY && ci.cut_level == CAB_ASSIST);
    CHECK(ci.seg_start && ci.t_event_ns == 777 && out[0] == 1);
    CHECK(a.assist_cut == 1 && a.queued[CAB_ASSIST] == 0 && a.preempts == 1);
    arb_next(&a, out, 40, &ci);
    arb_next(&a, out, 40, &ci); /* last 20 samples, then silence */
    CHECK(ci.level == CAB_SAFETY && ci.audio == 20 && out[19] == 1 && out[20] == 0);
    arb_next(&a, out, 40, &ci);
    CHECK(ci.level == -1 && a.playing == -1);

    /* compliance is rewound and replayed after the alert */
    arb_push(&a, CAB_COMPLIANCE, B, 100, 0, 0, "hos");
    arb_next(&a, out, 40, &ci);
    CHECK(ci.level == CAB_COMPLIANCE);
    arb_push(&a, CAB_SAFETY, A, 30, 0, 0, "fcw");
    arb_next(&a, out, 40, &ci);
    CHECK(ci.level == CAB_SAFETY && ci.cut_level == CAB_COMPLIANCE && ci.audio == 30);
    CHECK(out[29] == 1 && out[30] == 0); /* one level per chunk */
    arb_next(&a, out, 40, &ci);
    CHECK(ci.level == CAB_COMPLIANCE && ci.seg_start && out[0] == 2);
    arb_next(&a, out, 40, &ci);
    arb_next(&a, out, 40, &ci);
    CHECK(ci.audio == 20 && a.queued[CAB_COMPLIANCE] == 0);

    /* a warning waits behind an alert (assistant speech does not: below) */
    arb_push(&a, CAB_SAFETY, A, 40, 0, 0, "s1");
    CHECK(arb_push(&a, CAB_COMPLIANCE, B, 40, 0, 0, "later") == 0);
    arb_next(&a, out, 40, &ci);
    CHECK(ci.level == CAB_SAFETY);
    arb_next(&a, out, 40, &ci);
    CHECK(ci.level == CAB_COMPLIANCE && ci.cut_level == -1);

    /* assistant speech queued but not started when an alert arrives is
     * dropped; none is accepted while the alert is queued or playing */
    arb_init(&a);
    arb_push(&a, CAB_SAFETY, A, 60, 0, 0, "fcw");
    CHECK(arb_push(&a, CAB_ASSIST, C, 40, 0, 0, "late") == -2);
    CHECK(a.assist_cut == 1 && a.queued[CAB_ASSIST] == 0);
    arb_next(&a, out, 40, &ci);
    CHECK(ci.level == CAB_SAFETY);
    CHECK(arb_push(&a, CAB_ASSIST, C, 40, 0, 0, "during") == -2); /* still playing */
    arb_next(&a, out, 40, &ci);
    CHECK(arb_push(&a, CAB_ASSIST, C, 40, 0, 0, "after") == 0);   /* alert over */
    arb_free(&a);
    arb_init(&a);
    arb_push(&a, CAB_ASSIST, C, 40, 0, 0, "queued");                /* idle, not yet played */
    arb_push(&a, CAB_SAFETY, A, 40, 0, 0, "fcw");
    arb_next(&a, out, 40, &ci);
    CHECK(ci.level == CAB_SAFETY && ci.cut_level == CAB_ASSIST);
    CHECK(a.queued[CAB_ASSIST] == 0 && a.assist_cut == 1);
    arb_next(&a, out, 40, &ci);
    CHECK(ci.level == -1);

    /* a newer safety alert replaces the one playing, and starts at once */
    arb_free(&a);
    arb_init(&a);
    arb_push(&a, CAB_SAFETY, A, 100, 0, 1, "old");
    arb_next(&a, out, 40, &ci);
    CHECK(arb_push(&a, CAB_SAFETY, B, 100, 0, 2, "new") == 0);
    arb_next(&a, out, 40, &ci);
    CHECK(ci.level == CAB_SAFETY && ci.seg_start && ci.t_event_ns == 2 && out[0] == 2);
    CHECK(a.safety_replaced == 1 && a.queued[CAB_SAFETY] == 1);
    arb_free(&a);
    arb_init(&a);

    /* owned buffers are freed (checked under ASan), bad input rejected */
    int16_t *own = malloc(80 * sizeof *own);
    memset(own, 0, 80 * sizeof *own);
    CHECK(arb_push(&a, CAB_ASSIST, own, 80, 1, 0, "own") == 0);
    CHECK(arb_push(&a, (cab_level_t)7, A, 10, 0, 0, NULL) == -1);
    CHECK(arb_push(&a, CAB_SAFETY, A, 0, 0, 0, NULL) == -1);
    arb_free(&a);
    CHECK(a.queued[CAB_ASSIST] == 0);
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
}

static void test_wav(void)
{
    static uint8_t w[64];
    memcpy(w, "RIFF", 4);
    put32(w + 4, 36 + 8);
    memcpy(w + 8, "WAVEfmt ", 8);
    put32(w + 16, 16);
    put16(w + 20, 1);      /* PCM */
    put16(w + 22, 1);      /* mono */
    put32(w + 24, 24000);
    put32(w + 28, 48000);
    put16(w + 32, 2);
    put16(w + 34, 16);
    memcpy(w + 36, "data", 4);
    put32(w + 40, 8);
    put16(w + 44, 100);
    put16(w + 50, (uint16_t)-5);

    const int16_t *pcm;
    size_t n;
    uint32_t rate;
    CHECK(wav_parse(w, 52, &pcm, &n, &rate) == 0);
    CHECK(n == 4 && rate == 24000 && pcm[0] == 100 && pcm[3] == -5);
    CHECK(wav_parse(w, 50, &pcm, &n, &rate) == -1); /* truncated data */
    put16(w + 22, 2);
    CHECK(wav_parse(w, 52, &pcm, &n, &rate) == -1); /* stereo */
    CHECK(wav_parse((const uint8_t *)"RIFX", 4, &pcm, &n, &rate) == -1);
}

int main(void)
{
    struct { const char *name; void (*fn)(void); } T[] = {
        {"vehicle state merge and TTC", test_vstate},
        {"forward collision warning", test_fcw},
        {"workload and stale data", test_workload_and_stale},
        {"speaker arbitration and preemption", test_arbiter},
        {"WAV reader", test_wav},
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
