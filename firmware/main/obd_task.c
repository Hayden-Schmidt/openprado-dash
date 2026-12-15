#include "obd_task.h"

#include <string.h>

#include "ble_central.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "obd/elm327.h"

static const char *TAG = "obd";

static SemaphoreHandle_t s_mutex;
static vehicle_state_t s_state;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void blank_state(vehicle_state_t *s) {
    memset(s, 0, sizeof(*s));
    s->rpm = VEH_UNKNOWN_U16;
    s->speed_kph = VEH_UNKNOWN_U16;
    s->coolant_c = VEH_UNKNOWN_I16;
    s->intake_c = VEH_UNKNOWN_I16;
    s->load_pct = VEH_UNKNOWN_U16;
    s->throttle_pct = VEH_UNKNOWN_U16;
    s->map_kpa = VEH_UNKNOWN_U16;
    s->batt_mv = VEH_UNKNOWN_U16;
    s->link = VEH_LINK_SCANNING;
    s->stale = true;
}

void obd_state_init(void) {
    s_mutex = xSemaphoreCreateMutex();
    blank_state(&s_state);
}

void obd_state_publish(const vehicle_state_t *s) {
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
        s_state = *s;
        xSemaphoreGive(s_mutex);
    }
}

void obd_state_snapshot(vehicle_state_t *out) {
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
        *out = s_state;
        xSemaphoreGive(s_mutex);
    }
    // On timeout `out` keeps the caller's previous copy: one stale frame beats blocking the GUI.
}

// Every TX/RX line goes to serial in a format the host `replay` tool understands
// ("CAP T|R <ms> <text>"): grep the monitor log for "CAP " to turn a drive into a regression test.
static void log_cb(void *ctx, char dir, const char *line, uint32_t t) {
    (void)ctx;
    ESP_LOGI(TAG, "CAP %c %u %s", dir, (unsigned)t, line);
}

static void obd_task(void *arg) {
    (void)arg;
    static elm327_t elm; // large: keep off the task stack
    elm327_init(&elm);
    elm327_set_log_cb(&elm, log_cb, NULL);

    vehicle_state_t st;
    blank_state(&st);
    uint32_t gen_seen = 0;
    bool active = false;
    bool was_connected = false;

    for (;;) {
        const uint32_t now = now_ms();
        const ble_cen_state_t bs = ble_central_state();

        if (bs == BLE_CEN_READY) {
            const uint32_t g = ble_central_generation();
            uint8_t buf[96];
            if (!active || g != gen_seen) {
                gen_seen = g;
                active = true;
                was_connected = true;
                while (ble_central_read(buf, sizeof buf) > 0) {} // drop stale bytes from the old session
                elm327_reset(&elm, now);
                ESP_LOGI(TAG, "ELM327 init started");
            }
            size_t n;
            while ((n = ble_central_read(buf, sizeof buf)) > 0) elm327_feed(&elm, buf, n, now);
            uint8_t tx[40];
            const size_t tl = elm327_next_tx(&elm, tx, sizeof tx, now);
            if (tl > 0 && ble_central_write(tx, tl) != 0) ESP_LOGW(TAG, "BLE write failed");
            elm327_fill_state(&elm, &st, now);
        } else {
            active = false;
            uint8_t link;
            switch (bs) {
            case BLE_CEN_CONNECTING:
            case BLE_CEN_DISCOVERING: link = VEH_LINK_CONNECTING; break;
            case BLE_CEN_SCANNING: link = was_connected ? VEH_LINK_LOST : VEH_LINK_SCANNING; break;
            default: link = was_connected ? VEH_LINK_LOST : VEH_LINK_SCANNING; break;
            }
            if (st.link != link || !st.stale) {
                st.link = link;
                st.stale = true;
                st.sequence++;
            }
        }
        obd_state_publish(&st);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void obd_task_start(void) { xTaskCreate(obd_task, "obd_task", 4096, NULL, 4, NULL); }
