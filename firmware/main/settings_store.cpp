// NVS persistence for gui_settings_t. Debounced (flash wear), versioned blob.
#include "settings_store.h"

#include <cstring>

#include "display_driver.h"
#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "settings";
namespace {
struct Blob {
    uint32_t version;
    gui_settings_t s;
};
constexpr uint32_t kVersion = 1;
gui_settings_t g_pending;
bool g_dirty = false;
uint32_t g_dirty_ms = 0;
bool g_loaded = false;

void on_change(const gui_settings_t &s) {
    g_pending = s;
    g_dirty = true;
    g_dirty_ms = 0; // stamped by poll()
    display_driver_set_brightness(s.brightness_pct);
}
} // namespace

void settings_store_init(void) {
    nvs_handle_t h;
    if (nvs_open("prado", NVS_READONLY, &h) == ESP_OK) {
        Blob b;
        size_t len = sizeof(b);
        if (nvs_get_blob(h, "settings", &b, &len) == ESP_OK && len == sizeof(b) && b.version == kVersion) {
            gui_app_set_settings(b.s); // clamps
            ESP_LOGI(TAG, "loaded: redline=%d warn=%dC bright=%d%%", (int)b.s.rpm_red,
                     (int)b.s.coolant_warn_c, (int)b.s.brightness_pct);
        }
        nvs_close(h);
    }
    g_loaded = true;
    gui_app_set_settings_cb(on_change);
    g_dirty = false;
    display_driver_set_brightness(gui_app_settings().brightness_pct);
}

void settings_store_poll(uint32_t now_ms) {
    if (!g_dirty || !g_loaded) return;
    if (g_dirty_ms == 0) { g_dirty_ms = now_ms ? now_ms : 1; return; }
    if (now_ms - g_dirty_ms < 1000) return;
    nvs_handle_t h;
    if (nvs_open("prado", NVS_READWRITE, &h) == ESP_OK) {
        Blob b = {kVersion, g_pending};
        nvs_set_blob(h, "settings", &b, sizeof(b));
        nvs_commit(h);
        nvs_close(h);
    }
    g_dirty = false;
}
