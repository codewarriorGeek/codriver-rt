#include "dutylog.h"

#include <string.h>

/* Fixed little-endian layout so hashes match across hosts and QNX. */
static void put_u64(uint8_t *p, uint64_t v)
{
    for (int i = 0; i < 8; i++)
        p[i] = (uint8_t)(v >> (8 * i));
}

static void record_hash(const dutylog_record_t *r, uint8_t out[SHA256_LEN])
{
    uint8_t buf[8 + 8 + 1 + SHA256_LEN];
    put_u64(buf, r->seq);
    put_u64(buf + 8, (uint64_t)r->event.t);
    buf[16] = (uint8_t)r->event.status;
    memcpy(buf + 17, r->prev, SHA256_LEN);
    sha256_ctx c;
    sha256_init(&c);
    sha256_update(&c, buf, sizeof buf);
    sha256_final(&c, out);
}

void dutylog_append(const dutylog_record_t *prev_rec, hos_event_t event,
                    dutylog_record_t *out)
{
    out->seq = prev_rec ? prev_rec->seq + 1 : 0;
    out->event = event;
    if (prev_rec)
        memcpy(out->prev, prev_rec->hash, SHA256_LEN);
    else
        memset(out->prev, 0, SHA256_LEN);
    record_hash(out, out->hash);
}

size_t dutylog_verify(const dutylog_record_t *log, size_t n)
{
    static const uint8_t zero[SHA256_LEN];
    for (size_t i = 0; i < n; i++) {
        const uint8_t *want_prev = i == 0 ? zero : log[i - 1].hash;
        uint8_t h[SHA256_LEN];
        record_hash(&log[i], h);
        if (log[i].seq != i || memcmp(log[i].prev, want_prev, SHA256_LEN) != 0 ||
            memcmp(log[i].hash, h, SHA256_LEN) != 0)
            return i;
    }
    return n;
}
