#pragma once
// Pure display pipeline: vehicle_state_t (raw, ~5-10 Hz) -> display_model_t (smoothed, per frame).
// No LVGL/FreeRTOS; time is injected so it is host-testable. Integer maths only (no FPU on C3).
#include <stdbool.h>
#include <stdint.h>

#include "vehicle_state.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t rpm_max;        // gauge full scale
    uint16_t rpm_amber;      // amber zone start
    uint16_t rpm_red;        // red zone start
    int16_t  coolant_warn_c; // over-temp latch on
    int16_t  coolant_hyst_c; // latch off at warn - hyst
    uint16_t batt_low_mv;
    uint16_t rpm_tau_ms;     // smoothing time constants
    uint16_t speed_tau_ms;
} pipeline_cfg_t;

typedef struct {
    // Smoothed values. *_valid false => show "--".
    bool rpm_valid, speed_valid, coolant_valid, intake_valid, load_valid, throttle_valid, map_valid,
        batt_valid;
    int32_t rpm;
    int32_t speed_kph;
    int32_t coolant_c, intake_c, load_pct, throttle_pct, map_kpa, batt_mv;
    uint16_t rpm_max, rpm_amber, rpm_red; // from cfg, so the UI zones follow settings
    bool overtemp;       // latched with hysteresis
    bool batt_low;
    bool stale;          // grey the data
    uint8_t link;        // veh_link_t
    uint32_t trip_m;     // integrated from speed while running
    // Diagnostics passthrough
    char protocol;
    uint8_t pid_count;
    uint16_t err_count;
} display_model_t;

typedef struct {
    pipeline_cfg_t cfg;
    int32_t rpm_q8, speed_q8;
    bool rpm_init, speed_init;
    uint32_t last_ms;
    bool have_last;
    bool overtemp;
    uint32_t trip_mm;
    uint32_t trip_acc;
} pipeline_t;

void pipeline_default_cfg(pipeline_cfg_t *cfg);
void pipeline_init(pipeline_t *p, const pipeline_cfg_t *cfg);
void pipeline_reset_trip(pipeline_t *p);
void pipeline_step(pipeline_t *p, const vehicle_state_t *in, uint32_t now_ms, display_model_t *out);

#ifdef __cplusplus
}
#endif
