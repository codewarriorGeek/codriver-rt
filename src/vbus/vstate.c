#include "vstate.h"

#include <string.h>

int vstate_apply(vstate_t *v, const vbus_pkt_t *p, uint64_t rx_ns)
{
    if (p->seq == 0)
        memset(v, 0, sizeof *v);
    v->sim_t_us = p->t_us;

    if (p->type == VBUS_PKT_DUTY) {
        if (p->duty != v->duty || v->duty_changes == 0) {
            v->duty = p->duty;
            v->duty_t_us = p->t_us;
            v->duty_changes++;
            if (v->n_duty_log == VSTATE_DUTY_LOG) {
                memmove(v->duty_log, v->duty_log + 1, sizeof v->duty_log - sizeof v->duty_log[0]);
                v->n_duty_log--;
            }
            v->duty_log[v->n_duty_log].t_us = p->t_us;
            v->duty_log[v->n_duty_log].duty = p->duty;
            v->n_duty_log++;
        }
        return 0;
    }
    if (p->type == VBUS_PKT_MARK) {
        v->marks++;
        return 0;
    }

    j1939_signals_t s;
    if (j1939_decode(p->can_id, p->data, p->dlc, &s) != 1)
        return 0;
    if (v->frames == 0)
        v->t0_us = p->t_us;
    v->frames++;
    v->rx_ns = rx_ns;
    v->valid |= s.valid;
    if (s.valid & J1939_SIG_SPEED) v->speed_kmh = s.speed_kmh;
    if (s.valid & J1939_SIG_RPM) v->engine_rpm = s.engine_rpm;
    if (s.valid & J1939_SIG_BRAKE) v->brake_pct = s.brake_pct;
    if (s.valid & J1939_SIG_ACCEL) v->accel_mps2 = s.accel_mps2;
    if (s.valid & J1939_SIG_DIST) v->distance_km = s.distance_km;
    if (s.valid & J1939_SIG_ECON) v->econ_kmpl = s.econ_kmpl;
    if (s.valid & J1939_SIG_FUEL) v->fuel_pct = s.fuel_pct;
    if (j1939_pgn(p->can_id) == J1939_PGN_ACC1) {
        const uint32_t both = J1939_SIG_LEAD_SPEED | J1939_SIG_LEAD_DIST;
        v->lead_valid = (s.valid & both) == both;
        if (v->lead_valid) {
            v->lead_kmh = s.lead_kmh;
            v->lead_m = s.lead_m;
        }
    }
    return 1;
}

double vstate_ttc(const vstate_t *v)
{
    if (!v->lead_valid || !(v->valid & J1939_SIG_SPEED))
        return -1;
    double closing = (v->speed_kmh - v->lead_kmh) / 3.6;
    if (closing <= 0.1)
        return -1;
    return v->lead_m / closing;
}
