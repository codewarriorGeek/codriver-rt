/*
 * telemetryd: read-only telemetry from the QNX target to the cab display
 * (tools/dashboard). Priority 12, below everything on the safety path.
 *
 * Every 200 ms it sends one "state" datagram: vehicle (vbusd), driving
 * clocks (hosd), speaker (cabaudio). It also follows the services' event
 * logs (/tmp/<service>.log, the JSON lines warden collects) and forwards
 * each new event as it appears: requests and answers, alerts and their
 * latency, crashes and restarts.
 *
 * It only reads. It never writes to a service, so the display can never
 * affect the cab.
 *
 *   telemetryd [-d HOST:PORT]      (default 10.0.2.2:47500)
 */
#define _QNX_SOURCE
#include <arpa/inet.h>
#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../ipc/codriver_ipc.h"

static int fd = -1;
static struct sockaddr_in to;

static void send_line(const char *s)
{
    sendto(fd, s, strlen(s), 0, (struct sockaddr *)&to, sizeof to);
}

typedef struct {
    const char *name;
    off_t pos;
} follow_t;

static follow_t logs[] = {{"voiced", 0}, {"brain", 0},   {"guardian", 0}, {"cabaudio", 0},
                          {"hosd", 0},   {"warden", 0},  {"ttsd", 0},     {"vbusd", 0}};

/* Forwards complete new JSON lines of one log, tagged with the service. */
static void follow(follow_t *f, int first)
{
    char path[64];
    snprintf(path, sizeof path, "/tmp/%s.log", f->name);
    struct stat st;
    if (stat(path, &st) != 0)
        return;
    if (st.st_size < f->pos || first) /* truncated, or skip history at start (warden's is replayed) */
        f->pos = (first && strcmp(f->name, "warden")) ? st.st_size : 0;
    if (st.st_size == f->pos)
        return;
    FILE *in = fopen(path, "r");
    if (!in)
        return;
    fseeko(in, f->pos, SEEK_SET);
    char line[1400], out[1500];
    while (fgets(line, sizeof line, in)) {
        size_t n = strlen(line);
        if (n == 0 || line[n - 1] != '\n')
            break; /* incomplete: read it next time */
        f->pos += (off_t)n;
        line[n - 1] = '\0';
        if (line[0] != '{')
            continue;
        snprintf(out, sizeof out, "{\"src\":\"%s\",\"e\":%s}", f->name, line);
        send_line(out);
    }
    fclose(in);
}

int main(int argc, char **argv)
{
    const char *dest = "10.0.2.2:47500";
    if (argc == 3 && !strcmp(argv[1], "-d"))
        dest = argv[2];
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = cd_prio(12);
    pthread_setschedparam(pthread_self(), cd_policy(SCHED_RR), &sp);

    char host[64];
    snprintf(host, sizeof host, "%s", dest);
    char *c = strrchr(host, ':');
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons((uint16_t)(c ? atoi(c + 1) : 47500));
    if (c)
        *c = '\0';
    inet_pton(AF_INET, host, &to.sin_addr);
    fd = socket(AF_INET, SOCK_DGRAM, 0);

    int vfd = -1, hfd = -1, cfd = -1;
    printf("{\"ev\":\"telemetryd_ready\",\"to\":\"%s\",\"prio\":12}\n", dest);
    fflush(stdout);
    for (size_t i = 0; i < sizeof logs / sizeof logs[0]; i++)
        follow(&logs[i], 1);

    for (unsigned long tick = 0;; tick++) {
        if (vfd < 0) vfd = open(VBUS_PATH, O_RDONLY);
        if (hfd < 0) hfd = open(HOS_PATH, O_RDONLY);
        if (cfd < 0) cfd = open(CAB_PATH, O_RDONLY);
        vstate_t v;
        hos_report_t h;
        cab_status_t cs;
        int hv = vfd >= 0 && devctl(vfd, VBUS_DCMD_GET_STATE, &v, sizeof v, NULL) == EOK;
        int hh = hfd >= 0 && devctl(hfd, HOS_DCMD_GET, &h, sizeof h, NULL) == EOK && h.valid;
        int hc = cfd >= 0 && devctl(cfd, CAB_DCMD_STATUS, &cs, sizeof cs, NULL) == EOK;
        if (!hv && vfd >= 0) { close(vfd); vfd = -1; }
        if (!hh && hfd >= 0 && errno == EBADF) { close(hfd); hfd = -1; }
        if (!hc && cfd >= 0) { close(cfd); cfd = -1; }
        char s[1200];
        int n = snprintf(s, sizeof s, "{\"src\":\"state\",\"t\":%lu", tick);
        if (hv) {
            double ttc = vstate_ttc(&v);
            n += snprintf(s + n, sizeof s - n,
                          ",\"speed_kmh\":%.1f,\"lead\":%s,\"lead_m\":%.1f,\"lead_kmh\":%.1f,\"ttc\":%.2f,"
                          "\"brake_pct\":%.1f,\"fuel_pct\":%.1f,\"odo_km\":%.1f,\"econ_kmpl\":%.2f,\"frames\":%u",
                          v.speed_kmh, v.lead_valid ? "true" : "false", v.lead_m, v.lead_kmh, ttc, v.brake_pct,
                          v.fuel_pct, v.distance_km, v.econ_kmpl, v.frames);
        }
        if ((size_t)n >= sizeof s)
            n = sizeof s - 1;
        if (hh)
            n += snprintf(s + n, sizeof s - n,
                          ",\"duty\":\"%s\",\"can_drive_s\":%lld,\"drive_left_s\":%lld,\"window_left_s\":%lld,"
                          "\"until_break_s\":%lld,\"cycle_left_s\":%lld,\"log_len\":%u,\"chain_ok\":%s",
                          hos_status_name((hos_status_t)h.duty), (long long)h.clocks.can_drive,
                          (long long)h.clocks.drive_left, (long long)h.clocks.window_left,
                          (long long)h.clocks.until_break, (long long)h.clocks.cycle_left, h.log_len,
                          h.chain_ok ? "true" : "false");
        if ((size_t)n >= sizeof s)
            n = sizeof s - 1;
        if (hc)
            n += snprintf(s + n, sizeof s - n,
                          ",\"speaker\":%d,\"alerts\":%u,\"preempts\":%u,\"assist_cut\":%u,\"last_lat_us\":%.1f,"
                          "\"max_lat_us\":%.1f",
                          cs.playing, cs.alerts, cs.preempts, cs.assist_cut, cs.last_lat_ns / 1e3, cs.max_lat_ns / 1e3);
        if (n >= 0 && (size_t)n < sizeof s - 2) { /* never write past the buffer */
            snprintf(s + n, sizeof s - n, "}");
            send_line(s);
        }
        for (size_t i = 0; i < sizeof logs / sizeof logs[0]; i++)
            follow(&logs[i], 0);
        struct timespec ts = {0, 200000000L};
        nanosleep(&ts, NULL);
    }
}
