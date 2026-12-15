#pragma once
#include "gui_app.hpp"
#ifdef __cplusplus
extern "C" {
#endif
// Loads saved settings into the GUI (call before gui_app_init) and registers the persist hook.
void settings_store_init(void);
// Debounced save: call periodically with the current time; writes flash only after the settings
// have been quiet for 1 s.
void settings_store_poll(uint32_t now_ms);
#ifdef __cplusplus
}
#endif
