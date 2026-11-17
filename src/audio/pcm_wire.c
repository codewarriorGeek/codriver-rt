#include "pcm_wire.h"

#include <string.h>

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void put32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        p[i] = (uint8_t)(v >> (8 * i));
}

static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }

static uint32_t get32(const uint8_t *p)
{
    uint32_t v = 0;
    for (int i = 0; i < 4; i++)
        v |= (uint32_t)p[i] << (8 * i);
    return v;
}

int pcm_pkt_encode(const pcm_pkt_t *p, uint8_t *b, size_t cap)
{
    size_t len = PCM_HDR;
    if (p->type == PCM_DATA) {
        if (p->n_bytes > PCM_MAX_PAYLOAD)
            return -1;
        len += p->n_bytes;
    } else if (p->type != PCM_START && p->type != PCM_END) {
        return -1;
    }
    if (cap < len)
        return -1;

    memset(b, 0, PCM_HDR);
    b[0] = PCM_MAGIC0;
    b[1] = PCM_MAGIC1;
    b[2] = PCM_VERSION;
    b[3] = (uint8_t)p->type;
    put32(b + 4, p->seq);
    if (p->type == PCM_START) {
        put32(b + 8, p->sample_rate);
        b[12] = p->channels;
        b[13] = p->bits;
    } else if (p->type == PCM_DATA) {
        put16(b + 14, p->n_bytes);
        memcpy(b + PCM_HDR, p->data, p->n_bytes);
    }
    return (int)len;
}

int pcm_pkt_decode(const uint8_t *b, size_t len, pcm_pkt_t *p)
{
    if (len < PCM_HDR || b[0] != PCM_MAGIC0 || b[1] != PCM_MAGIC1 || b[2] != PCM_VERSION)
        return -1;
    memset(p, 0, sizeof *p);
    p->type = (pcm_type_t)b[3];
    p->seq = get32(b + 4);
    switch (p->type) {
    case PCM_START:
        p->sample_rate = get32(b + 8);
        p->channels = b[12];
        p->bits = b[13];
        return 0;
    case PCM_END:
        return 0;
    case PCM_DATA:
        p->n_bytes = get16(b + 14);
        if (p->n_bytes > PCM_MAX_PAYLOAD || len != (size_t)PCM_HDR + p->n_bytes)
            return -1;
        memcpy(p->data, b + PCM_HDR, p->n_bytes);
        return 0;
    }
    return -1;
}
