#include "j1939.h"

#include <math.h>
#include <string.h>

uint32_t j1939_pgn(uint32_t id)
{
    uint32_t edp_dp = (id >> 24) & 0x3u;
    uint32_t pf = (id >> 16) & 0xFFu;
    uint32_t ps = (id >> 8) & 0xFFu;
    return (edp_dp << 16) | (pf << 8) | (pf >= 240 ? ps : 0);
}

uint8_t j1939_source(uint32_t id) { return (uint8_t)(id & 0xFFu); }

uint32_t j1939_can_id(uint8_t priority, uint32_t pgn, uint8_t source)
{
    return ((uint32_t)(priority & 7u) << 26) | ((pgn & 0x3FFFFu) << 8) | source;
}

static unsigned u16le(const uint8_t *p) { return (unsigned)p[0] | ((unsigned)p[1] << 8); }

static void put16le(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

/* Rounds v / res to a raw value in [0, max], as J1939 senders do. */
static unsigned raw(double v, double res, double offset, unsigned max)
{
    double r = floor((v - offset) / res + 0.5);
    if (r < 0)
        return 0;
    if (r > max)
        return max;
    return (unsigned)r;
}

int j1939_decode(uint32_t can_id, const uint8_t *d, size_t dlc, j1939_signals_t *s)
{
    uint32_t pgn = j1939_pgn(can_id);
    s->valid = 0;
    switch (pgn) {
    case J1939_PGN_CCVS1:
    case J1939_PGN_EEC1:
    case J1939_PGN_EBC1:
    case J1939_PGN_ACC1:
    case J1939_PGN_VDC2:
    case J1939_PGN_VDHR:
    case J1939_PGN_LFE:
    case J1939_PGN_DD:
        break;
    default:
        return 0;
    }
    if (!d || dlc < 8)
        return -1;

    switch (pgn) {
    case J1939_PGN_CCVS1: {
        unsigned v = u16le(d + 1);
        if (v <= 0xFAFFu) { /* 0xFB00 and above are error / not available */
            s->speed_kmh = v / 256.0;
            s->valid |= J1939_SIG_SPEED;
        }
        break;
    }
    case J1939_PGN_EEC1: {
        unsigned v = u16le(d + 3);
        if (v <= 0xFAFFu) {
            s->engine_rpm = v * 0.125;
            s->valid |= J1939_SIG_RPM;
        }
        break;
    }
    case J1939_PGN_EBC1:
        if (d[1] <= 0xFAu) {
            s->brake_pct = d[1] * 0.4;
            s->valid |= J1939_SIG_BRAKE;
        }
        break;
    case J1939_PGN_ACC1:
        if (d[0] <= 0xFAu) {
            s->lead_kmh = d[0];
            s->valid |= J1939_SIG_LEAD_SPEED;
        }
        if (d[1] <= 0xFAu) {
            s->lead_m = d[1];
            s->valid |= J1939_SIG_LEAD_DIST;
        }
        break;
    case J1939_PGN_VDC2:
        if (d[7] <= 0xFAu) {
            s->accel_mps2 = d[7] * 0.1 - 12.5;
            s->valid |= J1939_SIG_ACCEL;
        }
        break;
    case J1939_PGN_VDHR: {
        uint32_t v = (uint32_t)d[0] | ((uint32_t)d[1] << 8) | ((uint32_t)d[2] << 16) |
                     ((uint32_t)d[3] << 24);
        if (v <= 0xFAFFFFFFu) {
            s->distance_km = v * 0.005;
            s->valid |= J1939_SIG_DIST;
        }
        break;
    }
    case J1939_PGN_LFE: {
        unsigned v = u16le(d + 4);
        if (v <= 0xFAFFu) {
            s->econ_kmpl = v / 512.0;
            s->valid |= J1939_SIG_ECON;
        }
        break;
    }
    case J1939_PGN_DD:
        if (d[1] <= 0xFAu) {
            s->fuel_pct = d[1] * 0.4;
            s->valid |= J1939_SIG_FUEL;
        }
        break;
    }
    return 1;
}

int j1939_encode(uint32_t pgn, const j1939_signals_t *s, uint8_t d[8])
{
    memset(d, 0xFF, 8);
    switch (pgn) {
    case J1939_PGN_CCVS1:
        if (s->valid & J1939_SIG_SPEED)
            put16le(d + 1, raw(s->speed_kmh, 1 / 256.0, 0, 0xFAFFu));
        return 0;
    case J1939_PGN_EEC1:
        if (s->valid & J1939_SIG_RPM)
            put16le(d + 3, raw(s->engine_rpm, 0.125, 0, 0xFAFFu));
        return 0;
    case J1939_PGN_EBC1:
        if (s->valid & J1939_SIG_BRAKE)
            d[1] = (uint8_t)raw(s->brake_pct, 0.4, 0, 250);
        return 0;
    case J1939_PGN_ACC1:
        if (s->valid & J1939_SIG_LEAD_SPEED)
            d[0] = (uint8_t)raw(s->lead_kmh, 1, 0, 250);
        if (s->valid & J1939_SIG_LEAD_DIST)
            d[1] = (uint8_t)raw(s->lead_m, 1, 0, 250);
        return 0;
    case J1939_PGN_VDC2:
        if (s->valid & J1939_SIG_ACCEL)
            d[7] = (uint8_t)raw(s->accel_mps2, 0.1, -12.5, 250);
        return 0;
    case J1939_PGN_VDHR:
        if (s->valid & J1939_SIG_DIST) {
            double r = floor(s->distance_km / 0.005 + 0.5);
            uint32_t v = r < 0 ? 0 : r > 0xFAFFFFFFu ? 0xFAFFFFFFu : (uint32_t)r;
            for (int i = 0; i < 4; i++)
                d[i] = (uint8_t)(v >> (8 * i));
        }
        return 0;
    case J1939_PGN_LFE:
        if (s->valid & J1939_SIG_ECON)
            put16le(d + 4, raw(s->econ_kmpl, 1 / 512.0, 0, 0xFAFFu));
        return 0;
    case J1939_PGN_DD:
        if (s->valid & J1939_SIG_FUEL)
            d[1] = (uint8_t)raw(s->fuel_pct, 0.4, 0, 250);
        return 0;
    }
    return -1;
}

static void put32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        p[i] = (uint8_t)(v >> (8 * i));
}

static uint32_t get32(const uint8_t *p)
{
    uint32_t v = 0;
    for (int i = 0; i < 4; i++)
        v |= (uint32_t)p[i] << (8 * i);
    return v;
}

static void put64(uint8_t *p, int64_t v)
{
    uint64_t u = (uint64_t)v;
    for (int i = 0; i < 8; i++)
        p[i] = (uint8_t)(u >> (8 * i));
}

static int64_t get64(const uint8_t *p)
{
    uint64_t u = 0;
    for (int i = 0; i < 8; i++)
        u |= (uint64_t)p[i] << (8 * i);
    return (int64_t)u;
}

int vbus_pkt_encode(const vbus_pkt_t *p, uint8_t *b, size_t cap)
{
    size_t len;
    switch (p->type) {
    case VBUS_PKT_CAN: len = 32; break;
    case VBUS_PKT_DUTY: len = 24; break;
    case VBUS_PKT_MARK: len = 17u + p->text_len; break;
    default: return -1;
    }
    if (cap < len || (p->type == VBUS_PKT_CAN && p->dlc > 8))
        return -1;
    memset(b, 0, len);
    b[0] = VBUS_MAGIC0;
    b[1] = VBUS_MAGIC1;
    b[2] = VBUS_VERSION;
    b[3] = (uint8_t)p->type;
    put32(b + 4, p->seq);
    put64(b + 8, p->t_us);
    if (p->type == VBUS_PKT_CAN) {
        put32(b + 16, p->can_id & 0x1FFFFFFFu);
        b[20] = p->dlc;
        memcpy(b + 24, p->data, p->dlc);
    } else if (p->type == VBUS_PKT_DUTY) {
        b[16] = p->duty;
    } else {
        b[16] = p->text_len;
        memcpy(b + 17, p->text, p->text_len);
    }
    return (int)len;
}

int vbus_pkt_decode(const uint8_t *b, size_t len, vbus_pkt_t *p)
{
    if (len < 17 || b[0] != VBUS_MAGIC0 || b[1] != VBUS_MAGIC1 || b[2] != VBUS_VERSION)
        return -1;
    memset(p, 0, sizeof *p);
    p->type = (vbus_type_t)b[3];
    p->seq = get32(b + 4);
    p->t_us = get64(b + 8);
    switch (p->type) {
    case VBUS_PKT_CAN:
        if (len != 32 || b[20] > 8)
            return -1;
        p->can_id = get32(b + 16) & 0x1FFFFFFFu;
        p->dlc = b[20];
        memcpy(p->data, b + 24, p->dlc);
        return 0;
    case VBUS_PKT_DUTY:
        if (len != 24 || b[16] > 3)
            return -1;
        p->duty = b[16];
        return 0;
    case VBUS_PKT_MARK:
        if (len != 17u + b[16])
            return -1;
        p->text_len = b[16];
        memcpy(p->text, b + 17, p->text_len);
        p->text[p->text_len] = '\0';
        return 0;
    }
    return -1;
}
