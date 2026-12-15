#include "pipeline.h"

#include <string.h>

void pipeline_default_cfg(pipeline_cfg_t *c) {
    c->rpm_max = 7000;
    c->rpm_amber = 5000;
    c->rpm_red = 5800;
    c->coolant_warn_c = 105;
    c->coolant_hyst_c = 5;
    c->batt_low_mv = 11800;
    c->rpm_tau_ms = 70;
    c->speed_tau_ms = 140;
}

void pipeline_init(pipeline_t *p, const pipeline_cfg_t *cfg) {
    memset(p, 0, sizeof(*p));
    p->cfg = *cfg;
}

void pipeline_reset_trip(pipeline_t *p) {
    p->trip_mm = 0;
    p->trip_acc = 0;
}

// Exponential-ish smoothing without a divide-by-zero or float: cur += (target-cur)*dt/(dt+tau).
static int32_t smooth_q8(int32_t cur_q8, int32_t target, uint32_t dt, uint32_t tau) {
    const int64_t t_q8 = (int64_t)target << 8;
    const int64_t denom = (int64_t)dt + (int64_t)tau;
    if (denom <= 0) return (int32_t)t_q8;
    return (int32_t)(cur_q8 + (t_q8 - cur_q8) * (int64_t)dt / denom);
}

void pipeline_step(pipeline_t *p, const vehicle_state_t *in, uint32_t now_ms, display_model_t *out) {
    uint32_t dt = p->have_last ? now_ms - p->last_ms : 0;
    if (dt > 1000) dt = 1000; // tab-out / long stall: don't integrate a huge step
    p->last_ms = now_ms;
    p->have_last = true;

    memset(out, 0, sizeof(*out));
    out->link = in->link;
    out->rpm_max = p->cfg.rpm_max;
    out->rpm_amber = p->cfg.rpm_amber;
    out->rpm_red = p->cfg.rpm_red;
    out->stale = in->stale || in->link != VEH_LINK_RUNNING;
    out->protocol = in->protocol;
    out->pid_count = in->pid_count;
    out->err_count = in->err_count;

    out->rpm_valid = in->rpm != VEH_UNKNOWN_U16;
    if (out->rpm_valid) {
        if (!p->rpm_init) {
            p->rpm_q8 = (int32_t)in->rpm << 8;
            p->rpm_init = true;
        } else {
            p->rpm_q8 = smooth_q8(p->rpm_q8, in->rpm, dt, p->cfg.rpm_tau_ms);
        }
        out->rpm = p->rpm_q8 >> 8;
    } else {
        p->rpm_init = false;
    }

    out->speed_valid = in->speed_kph != VEH_UNKNOWN_U16;
    if (out->speed_valid) {
        if (!p->speed_init) {
            p->speed_q8 = (int32_t)in->speed_kph << 8;
            p->speed_init = true;
        } else {
            p->speed_q8 = smooth_q8(p->speed_q8, in->speed_kph, dt, p->cfg.speed_tau_ms);
        }
        out->speed_kph = (p->speed_q8 + 128) >> 8;
    } else {
        p->speed_init = false;
    }

    out->coolant_valid = in->coolant_c != VEH_UNKNOWN_I16;
    out->coolant_c = in->coolant_c;
    out->intake_valid = in->intake_c != VEH_UNKNOWN_I16;
    out->intake_c = in->intake_c;
    out->load_valid = in->load_pct != VEH_UNKNOWN_U16;
    out->load_pct = in->load_pct;
    out->throttle_valid = in->throttle_pct != VEH_UNKNOWN_U16;
    out->throttle_pct = in->throttle_pct;
    out->map_valid = in->map_kpa != VEH_UNKNOWN_U16;
    out->map_kpa = in->map_kpa;
    out->batt_valid = in->batt_mv != VEH_UNKNOWN_U16;
    out->batt_mv = in->batt_mv;
    out->batt_low = out->batt_valid && in->batt_mv < p->cfg.batt_low_mv;

    // Over-temp latch with hysteresis; never asserted from stale data.
    if (out->coolant_valid && !out->stale) {
        if (in->coolant_c >= p->cfg.coolant_warn_c) {
            p->overtemp = true;
        } else if (in->coolant_c < p->cfg.coolant_warn_c - p->cfg.coolant_hyst_c) {
            p->overtemp = false;
        }
    } else if (!out->coolant_valid) {
        p->overtemp = false;
    }
    out->overtemp = p->overtemp;

    // Trip distance: mm += kph * dt_ms * 5/18 (1 km/h = 277.78 mm/s). Only while data is live.
    if (!out->stale && out->speed_valid) {
        p->trip_acc += (uint32_t)in->speed_kph * dt * 5u;
        p->trip_mm += p->trip_acc / 18u;
        p->trip_acc %= 18u;
    }
    out->trip_m = p->trip_mm / 1000u;
}
