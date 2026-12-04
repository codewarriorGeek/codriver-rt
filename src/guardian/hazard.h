/*
 * guardian's hazard rules, run on every vehicle update and every 10 ms tick.
 *
 *   FCW (forward collision warning): time to collision under ttc_on while
 *   moving at min_speed or more. It clears when TTC rises above ttc_off (or
 *   the gap stops closing), and re-arms only after rearm_s clear, so one
 *   hazard gives one alert.
 *
 *   Workload: high while FCW is active, under hard deceleration or heavy
 *   braking, and for hold_s after. brain defers non-urgent replies while it
 *   is high.
 *
 *   Stale: no CAN frame for stale_ms after data was flowing.
 *
 * Pure C11, no OS calls; tested on the host.
 */
#ifndef HAZARD_H
#define HAZARD_H

#include <stdint.h>

#include "../vbus/vstate.h"

typedef struct {
    double ttc_on;          /* s, raise FCW below this */
    double ttc_off;         /* s, clear FCW above this */
    double min_speed_kmh;
    double rearm_s;
    double decel_mps2;      /* workload high at or below -decel_mps2 */
    double brake_pct;       /* workload high at or above this pedal position */
    double hold_s;          /* workload stays high this long after the cause */
    double stale_ms;
} hz_params_t;

hz_params_t hz_default_params(void);

/* Event bits returned by hz_step. */
#define HZ_FCW_ON 0x01
#define HZ_FCW_OFF 0x02
#define HZ_WORKLOAD_HIGH 0x04
#define HZ_WORKLOAD_LOW 0x08
#define HZ_STALE_ON 0x10
#define HZ_STALE_OFF 0x20

typedef struct {
    hz_params_t p;
    int fcw;            /* FCW active */
    int workload;       /* workload high */
    int stale;
    uint64_t fcw_clear_ns;
    uint64_t high_ns;   /* last time a workload cause was present */
    double ttc;         /* last computed TTC, -1 if none */
    uint32_t n_fcw;     /* FCW alerts raised */
} hz_t;

void hz_init(hz_t *h, hz_params_t p);

/* Evaluates the rules for state v at time now_ns (CLOCK_MONOTONIC, same
 * clock as v->rx_ns). Returns the HZ_* transitions that happened. */
int hz_step(hz_t *h, const vstate_t *v, uint64_t now_ns);

#endif
