#include "ble_sim.h"

#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "obd/transport_fake.h"
#include "obd_task.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char *TAG = "elm_sim";

static fake_elm_t s_fake;
static uint16_t s_notify_handle;
static uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static uint8_t s_own_addr_type;

static const ble_uuid16_t kSvc = BLE_UUID16_INIT(0xFFF0);
static const ble_uuid16_t kNotify = BLE_UUID16_INIT(0xFFF1);
static const ble_uuid16_t kWrite = BLE_UUID16_INIT(0xFFF2);

static void advertise(void);

static void send_reply(const uint8_t *data, size_t len) {
    if (s_conn == BLE_HS_CONN_HANDLE_NONE) return;
    for (size_t off = 0; off < len;) {
        const size_t n = len - off > 20 ? 20 : len - off;
        struct os_mbuf *om = ble_hs_mbuf_from_flat(data + off, (uint16_t)n);
        if (om == NULL || ble_gatts_notify_custom(s_conn, s_notify_handle, om) != 0) return;
        off += n;
    }
}

static int access_cb(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg) {
    (void)conn; (void)attr; (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return 0;
    uint8_t in[64];
    uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
    if (len > sizeof in) len = sizeof in;
    if (os_mbuf_copydata(ctxt->om, 0, len, in) != 0) return BLE_ATT_ERR_UNLIKELY;
    fake_elm_set_time(&s_fake, (uint32_t)(esp_timer_get_time() / 1000));
    uint8_t out[160];
    const size_t n = fake_elm_feed_cmd(&s_fake, in, len, out, sizeof out);
    if (n) send_reply(out, n);
    return 0;
}

static const struct ble_gatt_svc_def kGatt[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &kSvc.u,
        .characteristics = (struct ble_gatt_chr_def[]){
            {.uuid = &kNotify.u, .access_cb = access_cb, .val_handle = &s_notify_handle,
             .flags = BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_READ},
            {.uuid = &kWrite.u, .access_cb = access_cb,
             .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP},
            {0},
        },
    },
    {0},
};

static int gap_cb(struct ble_gap_event *e, void *arg) {
    (void)arg;
    if (e->type == BLE_GAP_EVENT_CONNECT) {
        if (e->connect.status == 0) {
            s_conn = e->connect.conn_handle;
            fake_elm_init(&s_fake, 0); // fresh adapter state per connection
        } else {
            advertise();
        }
    } else if (e->type == BLE_GAP_EVENT_DISCONNECT) {
        s_conn = BLE_HS_CONN_HANDLE_NONE;
        advertise();
    }
    return 0;
}

static void advertise(void) {
    struct ble_hs_adv_fields f;
    memset(&f, 0, sizeof f);
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    f.name = (const uint8_t *)"OBDII-SIM";
    f.name_len = 9;
    f.name_is_complete = 1;
    f.uuids16 = &(ble_uuid16_t)BLE_UUID16_INIT(0xFFF0);
    f.num_uuids16 = 1;
    f.uuids16_is_complete = 1;
    ble_gap_adv_set_fields(&f);
    const struct ble_gap_adv_params p = {.conn_mode = BLE_GAP_CONN_MODE_UND, .disc_mode = BLE_GAP_DISC_MODE_GEN};
    ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &p, gap_cb, NULL);
}

static void on_sync(void) {
    ble_hs_id_infer_auto(0, &s_own_addr_type);
    advertise();
    ESP_LOGI(TAG, "advertising as OBDII-SIM");
}

static void host_task(void *p) {
    (void)p;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

// Also drives the local display from the fake's ground truth so the sim board shows the drive.
static void truth_task(void *p) {
    (void)p;
    for (;;) {
        vehicle_state_t s;
        fake_elm_set_time(&s_fake, (uint32_t)(esp_timer_get_time() / 1000));
        fake_elm_truth(&s_fake, &s);
        s.link = VEH_LINK_RUNNING;
        s.stale = false;
        obd_state_publish(&s);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void ble_sim_start(void) {
    fake_elm_init(&s_fake, 0);
    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.sync_cb = on_sync;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ESP_ERROR_CHECK(ble_gatts_count_cfg(kGatt));
    ESP_ERROR_CHECK(ble_gatts_add_svcs(kGatt));
    ble_svc_gap_device_name_set("OBDII-SIM");
    nimble_port_freertos_init(host_task);
    xTaskCreate(truth_task, "sim_truth", 3072, NULL, 3, NULL);
}
