/*
 * vbusdump: receives drive-sim packets on UDP and prints a once-a-second
 * summary (speed, radar, time to collision) plus every marker and duty change.
 * It checks the sim-to-QNX link before vbusd exists.
 *
 *   vbusdump [port]      (default 47100)
 */
#define _POSIX_C_SOURCE 200809L /* recv, ssize_t */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "../hos/hos.h"
#include "j1939.h"

int main(int argc, char **argv)
{
    int port = argc > 1 ? atoi(argv[1]) : 47100;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        perror("socket");
        return 1;
    }
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) < 0) {
        perror("bind");
        return 1;
    }
    printf("vbusdump: listening on udp/%d\n", port);
    fflush(stdout);

    j1939_signals_t now = {0}, s;
    unsigned long pkts = 0, bad = 0, gaps = 0;
    uint32_t next_seq = 0;
    int64_t last_print = 0;
    double min_ttc = 1e9;

    for (;;) {
        uint8_t buf[VBUS_MAX_PKT];
        ssize_t n = recv(fd, buf, sizeof buf, 0);
        if (n < 0) {
            perror("recv");
            return 1;
        }
        vbus_pkt_t p;
        if (vbus_pkt_decode(buf, (size_t)n, &p) != 0) {
            bad++;
            continue;
        }
        if (pkts > 0 && p.seq != next_seq)
            gaps++;
        if (p.seq == 0) { /* a new run of the simulator */
            pkts = bad = gaps = 0;
            min_ttc = 1e9;
            last_print = 0;
        }
        next_seq = p.seq + 1;
        pkts++;

        if (p.type == VBUS_PKT_DUTY) {
            printf("duty  %s at t=%lld\n", hos_status_name((hos_status_t)p.duty),
                   (long long)(p.t_us / 1000000));
        } else if (p.type == VBUS_PKT_MARK) {
            printf("mark  %s\n", p.text);
        } else if (j1939_decode(p.can_id, p.data, p.dlc, &s) == 1) {
            if (s.valid & J1939_SIG_SPEED) now.speed_kmh = s.speed_kmh;
            if (s.valid & J1939_SIG_RPM) now.engine_rpm = s.engine_rpm;
            if (s.valid & J1939_SIG_BRAKE) now.brake_pct = s.brake_pct;
            if (s.valid & J1939_SIG_ACCEL) now.accel_mps2 = s.accel_mps2;
            if (j1939_pgn(p.can_id) == J1939_PGN_ACC1) {
                now.valid = s.valid & (J1939_SIG_LEAD_SPEED | J1939_SIG_LEAD_DIST);
                now.lead_kmh = s.lead_kmh;
                now.lead_m = s.lead_m;
            }
        }

        double ttc = -1;
        if ((now.valid & J1939_SIG_LEAD_DIST) && (now.valid & J1939_SIG_LEAD_SPEED)) {
            double closing = (now.speed_kmh - now.lead_kmh) / 3.6;
            if (closing > 0.1) {
                ttc = now.lead_m / closing;
                if (ttc < min_ttc)
                    min_ttc = ttc;
            }
        }
        if (p.type == VBUS_PKT_CAN && p.t_us - last_print >= 1000000) {
            last_print = p.t_us;
            printf("t=%lld speed %5.1f km/h rpm %4.0f brake %4.1f%% accel %5.1f | lead %3.0f m %3.0f km/h ttc %s",
                   (long long)(p.t_us / 1000000), now.speed_kmh, now.engine_rpm, now.brake_pct,
                   now.accel_mps2, now.lead_m, now.lead_kmh, ttc < 0 ? "-" : "");
            if (ttc >= 0)
                printf("%.1f s", ttc);
            printf(" | pkts %lu bad %lu gaps %lu min_ttc %.1f\n", pkts, bad, gaps,
                   min_ttc < 1e9 ? min_ttc : -1.0);
            fflush(stdout);
        }
    }
}
