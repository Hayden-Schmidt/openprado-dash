#pragma once
#include "vehicle_state.h"

struct gui_settings_t {
    int32_t rpm_red;         // redline start (rpm); amber starts 800 below
    int32_t coolant_warn_c;  // over-temp warning
    int32_t brightness_pct;  // 10..100
};

void gui_app_init();
// Call every frame. `now_ms` is injected (SDL ticks in the sim, esp_timer on device).
void gui_app_update(const vehicle_state_t &state, uint32_t now_ms);

gui_settings_t gui_app_settings();
void gui_app_set_settings(const gui_settings_t &s);                 // clamps + applies + notifies
void gui_app_set_settings_cb(void (*cb)(const gui_settings_t &));   // persist / backlight hook
void gui_app_goto_page(int index);                                  // sim/testing
int gui_app_page_count();
