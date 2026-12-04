/* Decodes the vectors written by the Python drive simulator, so the encoder
 * on the host and the decoder on QNX cannot drift apart. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/vbus/j1939.h"

static int failures;

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            failures++;                                                \
        }                                                              \
    } while (0)

static size_t hex_bytes(const char *hex, uint8_t *out, size_t cap)
{
    size_t n = 0;
    while (hex[0] && hex[1] && n < cap) {
        unsigned v;
        if (sscanf(hex, "%2x", &v) != 1)
            break;
        out[n++] = (uint8_t)v;
        hex += 2;
    }
    return n;
}

static const struct {
    const char *name;
    uint32_t bit;
    size_t off;
} FIELDS[] = {
    {"speed_kmh", J1939_SIG_SPEED, offsetof(j1939_signals_t, speed_kmh)},
    {"engine_rpm", J1939_SIG_RPM, offsetof(j1939_signals_t, engine_rpm)},
    {"brake_pct", J1939_SIG_BRAKE, offsetof(j1939_signals_t, brake_pct)},
    {"lead_kmh", J1939_SIG_LEAD_SPEED, offsetof(j1939_signals_t, lead_kmh)},
    {"lead_m", J1939_SIG_LEAD_DIST, offsetof(j1939_signals_t, lead_m)},
    {"accel_mps2", J1939_SIG_ACCEL, offsetof(j1939_signals_t, accel_mps2)},
    {"distance_km", J1939_SIG_DIST, offsetof(j1939_signals_t, distance_km)},
    {"econ_kmpl", J1939_SIG_ECON, offsetof(j1939_signals_t, econ_kmpl)},
    {"fuel_pct", J1939_SIG_FUEL, offsetof(j1939_signals_t, fuel_pct)},
};

static void check_can_line(char *line)
{
    char *id_s = strtok(line, " \n");
    char *data_s = strtok(NULL, " \n");
    uint32_t id = (uint32_t)strtoul(id_s, NULL, 16);
    uint8_t data[8];
    CHECK(hex_bytes(data_s, data, 8) == 8);

    j1939_signals_t s;
    CHECK(j1939_decode(id, data, 8, &s) == 1);

    uint32_t want = 0;
    for (char *kv; (kv = strtok(NULL, " \n"));) {
        char *eq = strchr(kv, '=');
        *eq = '\0';
        double v = atof(eq + 1);
        for (size_t i = 0; i < sizeof FIELDS / sizeof FIELDS[0]; i++) {
            if (strcmp(kv, FIELDS[i].name) != 0)
                continue;
            want |= FIELDS[i].bit;
            double got = *(double *)((char *)&s + FIELDS[i].off);
            if (fabs(got - v) > 0.06) {
                printf("  FAIL %s: got %g, want %g\n", kv, got, v);
                failures++;
            }
        }
    }
    CHECK(s.valid == want);

    /* Re-encoding the decoded signals gives back the same bytes. */
    uint8_t again[8];
    CHECK(j1939_encode(j1939_pgn(id), &s, again) == 0);
    CHECK(memcmp(again, data, 8) == 0);
}

static void check_pkt_line(const char *hex)
{
    uint8_t buf[VBUS_MAX_PKT];
    size_t n = hex_bytes(hex, buf, sizeof buf);
    vbus_pkt_t p;
    CHECK(vbus_pkt_decode(buf, n, &p) == 0);
    CHECK(p.type == VBUS_PKT_CAN);
    CHECK(p.seq == 7);
    CHECK(p.t_us == 1764597600123456LL);
    CHECK(j1939_pgn(p.can_id) == J1939_PGN_CCVS1);
    CHECK(p.dlc == 8);

    uint8_t out[VBUS_MAX_PKT];
    CHECK(vbus_pkt_encode(&p, out, sizeof out) == (int)n);
    CHECK(memcmp(out, buf, n) == 0);
}

static void test_vectors(const char *path)
{
    FILE *f = fopen(path, "r");
    CHECK(f != NULL);
    if (!f)
        return;
    char line[512];
    int cans = 0, pkts = 0;
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, "CAN ", 4) == 0) {
            check_can_line(line + 4);
            cans++;
        } else if (strncmp(line, "PKT ", 4) == 0) {
            line[strcspn(line, "\n")] = '\0';
            check_pkt_line(line + 4);
            pkts++;
        }
    }
    fclose(f);
    CHECK(cans >= 8 && pkts == 1);
}

static void test_pgn(void)
{
    CHECK(j1939_pgn(0x18FEF100) == J1939_PGN_CCVS1);
    CHECK(j1939_pgn(0x0CF00400) == J1939_PGN_EEC1);
    /* PDU1 (PF < 240): the destination byte is not part of the PGN. */
    CHECK(j1939_pgn(0x18EA0017) == 0xEA00);
    CHECK(j1939_can_id(6, J1939_PGN_CCVS1, 0) == 0x18FEF100);
    CHECK(j1939_source(0x10FE6F2A) == 0x2A);
}

static void test_bad_input(void)
{
    j1939_signals_t s;
    uint8_t d[8] = {0};
    CHECK(j1939_decode(0x18FEF100, d, 7, &s) == -1);
    CHECK(j1939_decode(0x18FECA00, d, 8, &s) == 0); /* DM1: not ours */

    vbus_pkt_t p;
    uint8_t bad[32] = {'V', 'B', 1, VBUS_PKT_CAN};
    bad[20] = 9; /* dlc > 8 */
    CHECK(vbus_pkt_decode(bad, sizeof bad, &p) == -1);
    bad[20] = 8;
    CHECK(vbus_pkt_decode(bad, 31, &p) == -1);
    bad[1] = 'X';
    CHECK(vbus_pkt_decode(bad, sizeof bad, &p) == -1);

    uint8_t mark[17 + 5] = {'V', 'B', 1, VBUS_PKT_MARK};
    mark[16] = 5;
    memcpy(mark + 17, "hello", 5);
    CHECK(vbus_pkt_decode(mark, sizeof mark, &p) == 0 && strcmp(p.text, "hello") == 0);
    CHECK(vbus_pkt_decode(mark, sizeof mark - 1, &p) == -1);
}

int main(int argc, char **argv)
{
    const char *vectors = argc > 1 ? argv[1] : "tests/vectors/j1939.txt";
    struct {
        int before;
    } r;
    r.before = failures;
    test_pgn();
    printf("%s pgn and id\n", failures == r.before ? "ok  " : "FAIL");
    r.before = failures;
    test_vectors(vectors);
    printf("%s simulator vectors\n", failures == r.before ? "ok  " : "FAIL");
    r.before = failures;
    test_bad_input();
    printf("%s bad input\n", failures == r.before ? "ok  " : "FAIL");
    printf("3 tests, %d failed checks\n", failures);
    return failures != 0;
}
