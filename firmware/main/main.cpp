// PradoDash firmware entry. Task layout (single-core ESP32-C3):
//   gui_task  (prio 5): LVGL + page logic, reads vehicle_state snapshots only
//   obd_task  (prio 4): sole writer of vehicle_state; ELM327 core <-> BLE pipe
//   NimBLE host + ble_ctl: BLE central (scan/connect/discover)
#include "board_profile.h"
#include "display_driver.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gui_app.hpp"
#include "lvgl.h"
#include "nvs_flash.h"
#include "obd_task.h"
#include "settings_store.h"
#include "touch_driver.h"

#if defined(PRADO_ELM_SIM)
#include "ble_sim.h"
#else
#include "ble_central.h"
#endif

static const char *TAG = "main";

static uint32_t platform_now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void gui_task(void *arg) {
    (void)arg;
    lv_init();
    lv_tick_set_cb(platform_now_ms);
    display_driver_init();
    touch_driver_init();
    settings_store_init();
    gui_app_init();
    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    ESP_LOGI(TAG, "LVGL heap after init: %u%% used, %u bytes free", (unsigned)mon.used_pct,
             (unsigned)mon.free_size);

    static vehicle_state_t st;
    obd_state_snapshot(&st);
    gui_app_update(st, platform_now_ms());
    lv_timer_handler(); // first frame before the panel lights
    display_driver_backlight_on();

    for (;;) {
        const uint32_t now = platform_now_ms();
        obd_state_snapshot(&st);
        gui_app_update(st, now);
        settings_store_poll(now);
        uint32_t idle_ms = lv_timer_handler();
        if (idle_ms > 16) idle_ms = 16; // keep animation pacing even when LVGL is idle
        vTaskDelay(pdMS_TO_TICKS(idle_ms > 0 ? idle_ms : 1));
    }
}

extern "C" void app_main(void) {
    display_driver_hold_dark();
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        e = nvs_flash_init();
    }
    ESP_ERROR_CHECK(e);
    obd_state_init();
    xTaskCreate(gui_task, "gui_task", 8192, NULL, 5, NULL);
#if defined(PRADO_ELM_SIM)
    ESP_LOGI(TAG, "ELM327 SIMULATOR build: advertising as a fake adapter");
    ble_sim_start();
#else
    ble_central_init();
    obd_task_start();
    ESP_LOGI(TAG, "PradoDash started");
#endif
}
