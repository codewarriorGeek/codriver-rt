/*
 * sayout: stream a 16-bit PCM WAV out as CoDriver voice-out packets (UDP).
 *
 * The QNX target has no sound driver in the VM, so speech is produced here
 * and the samples are shipped to a listener that plays them (the host
 * speaker in the demo, a codec on real hardware). DATA packets are paced to
 * real time so a slow or lossy link does not have to buffer the whole clip.
 *
 *   sayout FILE.wav [HOST] [PORT]      (default 10.0.2.2 47200)
 *
 * 10.0.2.2 is the QEMU user-net gateway, i.e. the host. The wire format is
 * src/audio/pcm_wire.h; the listener is tools/playout/playout.py.
 */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "pcm_wire.h"

static uint32_t rd32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

/* Reads a PCM-16 WAV into *pcm (malloc'd). Returns 0, or -1 on a bad file. */
static int read_wav(const char *path, uint8_t **pcm, uint32_t *n_bytes,
                    uint32_t *rate, uint16_t *channels, uint16_t *bits)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        perror("open wav");
        return -1;
    }
    uint8_t hdr[12];
    if (fread(hdr, 1, 12, f) != 12 || memcmp(hdr, "RIFF", 4) || memcmp(hdr + 8, "WAVE", 4)) {
        fprintf(stderr, "not a WAV file\n");
        fclose(f);
        return -1;
    }
    int have_fmt = 0;
    *pcm = NULL;
    *n_bytes = 0;
    uint8_t ch[8];
    while (fread(ch, 1, 8, f) == 8) {
        uint32_t sz = rd32(ch + 4);
        if (!memcmp(ch, "fmt ", 4)) {
            uint8_t fmt[16];
            if (sz < 16 || fread(fmt, 1, 16, f) != 16)
                break;
            if (rd16(fmt) != 1) {
                fprintf(stderr, "WAV is not PCM\n");
                fclose(f);
                return -1;
            }
            *channels = rd16(fmt + 2);
            *rate = rd32(fmt + 4);
            *bits = rd16(fmt + 14);
            if (sz > 16)
                fseek(f, (long)(sz - 16), SEEK_CUR);
            have_fmt = 1;
        } else if (!memcmp(ch, "data", 4)) {
            *pcm = malloc(sz);
            if (!*pcm || fread(*pcm, 1, sz, f) != sz) {
                fprintf(stderr, "short data chunk\n");
                free(*pcm);
                fclose(f);
                return -1;
            }
            *n_bytes = sz;
            break;
        } else {
            fseek(f, (long)(sz + (sz & 1)), SEEK_CUR); /* chunks are word-aligned */
        }
    }
    fclose(f);
    if (!have_fmt || !*pcm || *bits != 16) {
        fprintf(stderr, "need a 16-bit PCM WAV with fmt and data\n");
        free(*pcm);
        return -1;
    }
    return 0;
}

static void send_pkt(int fd, const struct sockaddr_in *to, const pcm_pkt_t *p)
{
    uint8_t buf[PCM_MAX_PKT];
    int n = pcm_pkt_encode(p, buf, sizeof buf);
    if (n > 0)
        sendto(fd, buf, (size_t)n, 0, (const struct sockaddr *)to, sizeof *to);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s FILE.wav [HOST] [PORT]\n", argv[0]);
        return 2;
    }
    const char *host = argc > 2 ? argv[2] : "10.0.2.2";
    int port = argc > 3 ? atoi(argv[3]) : 47200;

    uint8_t *pcm = NULL;
    uint32_t n_bytes = 0, rate = 0;
    uint16_t channels = 0, bits = 0;
    if (read_wav(argv[1], &pcm, &n_bytes, &rate, &channels, &bits) != 0)
        return 1;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        perror("socket");
        free(pcm);
        return 1;
    }
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host, &to.sin_addr) != 1) {
        fprintf(stderr, "bad host %s\n", host);
        free(pcm);
        close(fd);
        return 1;
    }

    uint32_t seq = 0;
    pcm_pkt_t p = {0};
    p.type = PCM_START;
    p.seq = seq++;
    p.sample_rate = rate;
    p.channels = (uint8_t)channels;
    p.bits = (uint8_t)bits;
    send_pkt(fd, &to, &p);

    uint32_t frame = channels * (bits / 8);
    uint32_t sent = 0;
    while (sent < n_bytes) {
        uint32_t chunk = n_bytes - sent;
        if (chunk > PCM_MAX_PAYLOAD)
            chunk = PCM_MAX_PAYLOAD;
        chunk -= chunk % frame; /* whole frames per packet */
        if (chunk == 0)
            break;
        memset(&p, 0, sizeof p);
        p.type = PCM_DATA;
        p.seq = seq++;
        p.n_bytes = (uint16_t)chunk;
        memcpy(p.data, pcm + sent, chunk);
        send_pkt(fd, &to, &p);
        sent += chunk;

        /* pace to real time: this packet holds chunk/frame samples */
        uint64_t ns = (uint64_t)(chunk / frame) * 1000000000ull / rate;
        struct timespec ts = {(time_t)(ns / 1000000000ull), (long)(ns % 1000000000ull)};
        nanosleep(&ts, NULL);
    }

    memset(&p, 0, sizeof p);
    p.type = PCM_END;
    p.seq = seq++;
    send_pkt(fd, &to, &p);

    printf("sayout: %u bytes, %u Hz, %u ch -> %s:%d (%u packets)\n",
           n_bytes, rate, channels, host, port, seq);
    free(pcm);
    close(fd);
    return 0;
}
