#include "wav.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

int wav_parse(const uint8_t *buf, size_t len, const int16_t **pcm, size_t *n, uint32_t *rate)
{
    if (len < 12 || memcmp(buf, "RIFF", 4) || memcmp(buf + 8, "WAVE", 4))
        return -1;
    size_t off = 12;
    int have_fmt = 0;
    while (off + 8 <= len) {
        const uint8_t *ch = buf + off;
        uint32_t sz = rd32(ch + 4);
        if (sz > len - off - 8)
            return -1;
        if (!memcmp(ch, "fmt ", 4)) {
            if (sz < 16)
                return -1;
            if (rd16(ch + 8) != 1 || rd16(ch + 10) != 1 || rd16(ch + 22) != 16)
                return -1; /* PCM, mono, 16-bit */
            *rate = rd32(ch + 12);
            have_fmt = 1;
        } else if (!memcmp(ch, "data", 4)) {
            if (!have_fmt || (sz & 1) || ((uintptr_t)(ch + 8) & 1))
                return -1;
            *pcm = (const int16_t *)(const void *)(ch + 8);
            *n = sz / 2;
            return 0;
        }
        off += 8 + sz + (sz & 1);
    }
    return -1;
}

int wav_load(const char *path, int16_t **pcm, size_t *n, uint32_t *rate)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return -1;
    uint8_t *buf = NULL;
    long len = -1;
    if (fseek(f, 0, SEEK_END) == 0)
        len = ftell(f);
    if (len > 0 && len < (64L << 20) && fseek(f, 0, SEEK_SET) == 0) {
        buf = malloc((size_t)len);
        if (buf && fread(buf, 1, (size_t)len, f) != (size_t)len) {
            free(buf);
            buf = NULL;
        }
    }
    fclose(f);
    if (!buf)
        return -1;
    const int16_t *p;
    int rc = wav_parse(buf, (size_t)len, &p, n, rate);
    if (rc == 0) {
        *pcm = malloc(*n * sizeof **pcm + 1);
        if (*pcm)
            memcpy(*pcm, p, *n * sizeof **pcm);
        else
            rc = -1;
    }
    free(buf);
    return rc;
}
