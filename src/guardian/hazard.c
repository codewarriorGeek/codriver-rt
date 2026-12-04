#include "hazard.h"

#include <string.h>

hz_params_t hz_default_params(void)
{
    hz_params_t p;
    p.ttc_on = 2.7;
    p.ttc_off = 4.0;
    p.min_speed_kmh = 20.0;
    p.rearm_s = 3.0;
    p.decel_mps2 = 2.5;
    p.brake_pct = 30.0;
    p.hold_s = 5.0;
    p.stale_ms = 500.0;
    return p;
}

void hz_init(hz_t *h, hz_params_t p)
{
    memset(h, 0, sizeof *h);
    h->p = p;
    h->ttc = -1;
}

static uint64_t s_to_ns(double s) { return (uint64_t)(s * 1e9); }

int hz_step(hz_t *h, const vstate_t *v, uint64_t now_ns)
{
    int ev = 0;
    if (v->frames == 0) /* no data yet (or a simulator restart) */
        return 0;

    /* stale data */
    int stale = now_ns > v->rx_ns && (now_ns - v->rx_ns) > (uint64_t)(h->p.stale_ms * 1e6);
    if (stale != h->stale) {
        h->stale = stale;
        ev |= stale ? HZ_STALE_ON : HZ_STALE_OFF;
    }

    /* forward collision */
    h->ttc = vstate_ttc(v);
    int danger = h->ttc >= 0 && h->ttc < h->p.ttc_on && v->speed_kmh >= h->p.min_speed_kmh;
    if (!h->fcw) {
        int armed = h->n_fcw == 0 || now_ns - h->fcw_clear_ns >= s_to_ns(h->p.rearm_s);
        if (danger && armed && !stale) {
            h->fcw = 1;
            h->n_fcw++;
            ev |= HZ_FCW_ON;
        }
    } else if (h->ttc < 0 || h->ttc > h->p.ttc_off) {
        h->fcw = 0;
        h->fcw_clear_ns = now_ns;
        ev |= HZ_FCW_OFF;
    }

    /* driver workload */
    int cause = h->fcw || v->accel_mps2 <= -h->p.decel_mps2 || v->brake_pct >= h->p.brake_pct;
    if (cause)
        h->high_ns = now_ns;
    int high = cause || (h->high_ns && now_ns - h->high_ns < s_to_ns(h->p.hold_s));
    if (high != h->workload) {
        h->workload = high;
        ev |= high ? HZ_WORKLOAD_HIGH : HZ_WORKLOAD_LOW;
    }
    return ev;
}
