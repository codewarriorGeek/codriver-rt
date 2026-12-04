/*
 * cabctl: talk to cabaudio from the shell.
 *
 *   cabctl play CLIP [safety|compliance|assist]   queue a pre-rendered clip
 *   cabctl say FILE.wav                           write a WAV's PCM at ASSIST level
 *   cabctl flush safety|compliance|assist
 *   cabctl status
 */
#define _QNX_SOURCE
#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../audio/wav.h"
#include "../ipc/codriver_ipc.h"
#include "arbiter.h"

static int level_of(const char *s)
{
    if (!strcmp(s, "safety")) return CAB_SAFETY;
    if (!strcmp(s, "compliance")) return CAB_COMPLIANCE;
    if (!strcmp(s, "assist")) return CAB_ASSIST;
    return -1;
}

static int usage(const char *a0)
{
    fprintf(stderr, "usage: %s play CLIP [safety|compliance|assist] | say FILE.wav | "
                    "flush LEVEL | status\n", a0);
    return 2;
}

int main(int argc, char **argv)
{
    if (argc < 2)
        return usage(argv[0]);
    int fd = open(CAB_PATH, O_RDWR);
    if (fd < 0) {
        perror(CAB_PATH);
        return 1;
    }
    const char *cmd = argv[1];
    if (!strcmp(cmd, "play") && argc >= 3) {
        cab_play_t r;
        memset(&r, 0, sizeof r);
        r.level = argc > 3 ? level_of(argv[3]) : CAB_ASSIST;
        if (r.level < 0)
            return usage(argv[0]);
        strncpy(r.clip, argv[2], sizeof r.clip - 1);
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        r.t_event_ns = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
        int rc = devctl(fd, CAB_DCMD_PLAY, &r, sizeof r, NULL);
        if (rc != EOK) {
            fprintf(stderr, "play %s: %s\n", r.clip, strerror(rc));
            return 1;
        }
    } else if (!strcmp(cmd, "say") && argc >= 3) {
        int16_t *pcm;
        size_t n;
        uint32_t rate;
        if (wav_load(argv[2], &pcm, &n, &rate) != 0 || rate != CAB_RATE) {
            fprintf(stderr, "%s: need a %d Hz mono 16-bit WAV\n", argv[2], CAB_RATE);
            return 1;
        }
        ssize_t w = write(fd, pcm, n * 2);
        free(pcm);
        if (w != (ssize_t)(n * 2)) {
            perror("write");
            return 1;
        }
    } else if (!strcmp(cmd, "flush") && argc >= 3) {
        int32_t l = level_of(argv[2]);
        int n = 0;
        if (l < 0)
            return usage(argv[0]);
        int rc = devctl(fd, CAB_DCMD_FLUSH, &l, sizeof l, &n);
        if (rc != EOK) {
            fprintf(stderr, "flush: %s\n", strerror(rc));
            return 1;
        }
        printf("dropped %d\n", n);
    } else if (!strcmp(cmd, "status")) {
        char b[600];
        ssize_t n = read(fd, b, sizeof b - 1);
        if (n > 0)
            fwrite(b, 1, (size_t)n, stdout);
    } else {
        return usage(argv[0]);
    }
    close(fd);
    return 0;
}
