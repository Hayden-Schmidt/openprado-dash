#pragma once
#include <memory>

#include "screen.hpp"
#include "gui_app.hpp"

// Round-panel pages (touch navigation). Each is a full Screen; gui_app switches between them.
Screen *make_home_screen();     // speed + RPM ring + coolant chip
Screen *make_coolant_screen();  // coolant arc gauge
Screen *make_engine_screen();   // load / throttle / intake / MAP bars
Screen *make_trip_screen();     // battery volts + trip distance
Screen *make_diag_screen();     // link / protocol / PID count / errors
// Rect-panel single page (no touch): everything at a glance.
Screen *make_rect_screen();

Screen *make_settings_screen(void (*on_back)());
