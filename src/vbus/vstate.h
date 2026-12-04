/*
 * The vehicle state that vbusd keeps from the J1939 stream and serves to
 * other processes (guardian, hosd, brain) at /dev/vehicle.
 *
 * Pure C11 with no OS calls, shared by vbusd on QNX and the host tests.
 * The struct is also the payload of the VBUS_DCMD_GET_STATE devctl, so it
 * has fixed-width fields only.
 */
#ifndef VSTATE_H
#define VSTATE_H

#include <stdint.h>

#include "j1939.h"

#define VSTATE_DUTY_LOG 32

typedef struct {
    int64_t t_us;         /* scenario clock of the change */
    uint8_t duty;         /* hos_status_t */
    uint8_t pad[7];
} vduty_t;

typedef struct {
    uint32_t frames;      /* CAN frames applied since the last simulator restart */
    uint32_t valid;       /* J1939_SIG_* seen at least once */
    int32_t lead_valid;   /* the last ACC1 frame carried a lead vehicle */
    uint8_t duty;         /* hos_status_t from the last DUTY packet */
    uint8_t pad[3];
    uint32_t duty_changes;
    uint32_t marks;       /* scenario markers seen */
    int64_t sim_t_us;     /* scenario clock of the newest packet */
    int64_t duty_t_us;    /* scenario clock of the last duty change */
    int64_t t0_us;        /* scenario clock of the first vehicle frame (scenario time 0) */
    uint64_t rx_ns;       /* CLOCK_MONOTONIC when the newest CAN frame arrived */
    double speed_kmh;
    double engine_rpm;
    double brake_pct;
    double accel_mps2;
    double lead_kmh;
    double lead_m;
    double distance_km;   /* odometer */
    double econ_kmpl;     /* average fuel economy */
    double fuel_pct;      /* fuel level */
    /* the last VSTATE_DUTY_LOG duty changes, oldest first; duty_changes
     * counts all of them, so a reader can tell whether it missed any */
    uint32_t n_duty_log;
    uint32_t pad2;
    vduty_t duty_log[VSTATE_DUTY_LOG];
} vstate_t;

/* Applies one decoded packet that arrived at rx_ns. A packet with sequence
 * number 0 starts a new simulator run and clears the state first.
 * Returns 1 if the packet changed the vehicle signals (a CAN frame of a
 * known PGN), 0 otherwise. */
int vstate_apply(vstate_t *v, const vbus_pkt_t *p, uint64_t rx_ns);

/* Time to collision with the lead vehicle in seconds, or -1 when there is no
 * lead vehicle or the gap is not closing. */
double vstate_ttc(const vstate_t *v);

#endif
