#include "ble_central.h"

#include <ctype.h>
#include <stdbool.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs.h"
#include "services/gap/ble_svc_gap.h"

static const char *TAG = "ble_cen";

#define MAX_SVCS 8
#define MAX_CHRS 24
#define SCAN_MS 6000
#define NVS_NS "prado"
#define NVS_KEY_ADDR "elm_addr"

typedef struct {
    uint16_t start, end;
    ble_uuid_any_t uuid;
} svc_t;
typedef struct {
    uint8_t svc;
    uint16_t def_handle, val_handle;
    uint8_t props;
    ble_uuid_any_t uuid;
} chr_t;

static volatile ble_cen_state_t s_state = BLE_CEN_IDLE;
static volatile uint32_t s_generation;
static uint8_t s_own_addr_type;
static uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_mtu = 23;
static StreamBufferHandle_t s_rx;

// Scan result
static ble_addr_t s_best;
static int s_best_score;
static bool s_have_saved;
static ble_addr_t s_saved;

// GATT discovery
static svc_t s_svcs[MAX_SVCS];
static int s_nsvc, s_svc_i;
static chr_t s_chrs[MAX_CHRS];
static int s_nchr;
static uint16_t s_notify_val, s_write_val, s_cccd;
static bool s_notify_is_indicate, s_write_no_rsp;

static uint32_t s_next_scan_ms;
static uint32_t s_backoff_ms = 1000;

static int gap_cb(struct ble_gap_event *event, void *arg);

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void set_state(ble_cen_state_t s) { s_state = s; }

// ---------------------------------------------------------------------------------------------
static bool contains_ci(const char *hay, size_t n, const char *needle) {
    const size_t m = strlen(needle);
    if (m == 0 || n < m) return false;
    for (size_t i = 0; i + m <= n; ++i) {
        size_t j = 0;
        while (j < m && toupper((unsigned char)hay[i + j]) == toupper((unsigned char)needle[j])) ++j;
        if (j == m) return true;
    }
    return false;
}

static int score_adv(const struct ble_gap_disc_desc *d, const struct ble_hs_adv_fields *f) {
    if (d->event_type != BLE_HCI_ADV_RPT_EVTYPE_ADV_IND && d->event_type != BLE_HCI_ADV_RPT_EVTYPE_DIR_IND)
        return -1; // not connectable
    if (s_have_saved && memcmp(d->addr.val, s_saved.val, 6) == 0) return 100;
    int score = 0;
#ifdef PRADO_ELM_NAME_HINT
    if (f->name && contains_ci((const char *)f->name, f->name_len, PRADO_ELM_NAME_HINT)) return 95;
#endif
    static const char *kNames[] = {"OBD", "ELM", "VLINK", "V-LINK", "VGATE", "ICAR", "VEEPEAK",
                                   "KONNWEI", "CARISTA", "LELINK", "FIXD", "SCAN", "CAR"};
    if (f->name) {
        for (size_t i = 0; i < sizeof(kNames) / sizeof(kNames[0]); ++i) {
            if (contains_ci((const char *)f->name, f->name_len, kNames[i])) { score = 60; break; }
        }
    }
    for (int i = 0; i < f->num_uuids16; ++i) {
        const uint16_t u = f->uuids16[i].value;
        if (u == 0xFFF0 || u == 0xFFE0 || u == 0x18F0) { if (score < 50) score = 50; }
    }
    return score;
}

static void log_adv(const struct ble_gap_disc_desc *d, const struct ble_hs_adv_fields *f, int score) {
    char name[32] = "";
    if (f->name) {
        size_t n = f->name_len < sizeof(name) - 1 ? f->name_len : sizeof(name) - 1;
        memcpy(name, f->name, n);
        name[n] = 0;
    }
    ESP_LOGI(TAG, "adv %02x:%02x:%02x:%02x:%02x:%02x rssi=%d name='%s' score=%d",
             d->addr.val[5], d->addr.val[4], d->addr.val[3], d->addr.val[2], d->addr.val[1],
             d->addr.val[0], d->rssi, name, score);
}

// ---------------------------------------------------------------------------------------------
static void load_saved_addr(void) {
    nvs_handle_t h;
    s_have_saved = false;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    uint8_t buf[7];
    size_t len = sizeof(buf);
    if (nvs_get_blob(h, NVS_KEY_ADDR, buf, &len) == ESP_OK && len == 7) {
        s_saved.type = buf[0];
        memcpy(s_saved.val, buf + 1, 6);
        s_have_saved = true;
    }
    nvs_close(h);
}

static void save_addr(const ble_addr_t *a) {
    if (s_have_saved && memcmp(a->val, s_saved.val, 6) == 0) return;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    uint8_t buf[7];
    buf[0] = a->type;
    memcpy(buf + 1, a->val, 6);
    nvs_set_blob(h, NVS_KEY_ADDR, buf, sizeof(buf));
    nvs_commit(h);
    nvs_close(h);
    s_saved = *a;
    s_have_saved = true;
}

// ---------------------------------------------------------------------------------------------
static void schedule_rescan(void) {
    set_state(BLE_CEN_IDLE);
    s_next_scan_ms = now_ms() + s_backoff_ms;
    if (s_backoff_ms < 15000) s_backoff_ms *= 2;
    if (s_backoff_ms > 15000) s_backoff_ms = 15000;
}

static void drop_link(void) {
    if (s_conn != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(s_conn, BLE_ERR_REM_USER_CONN_TERM);
}

static void start_scan(void) {
    s_best_score = 0;
    const struct ble_gap_disc_params dp = {.filter_duplicates = 1, .passive = 0};
    const int rc = ble_gap_disc(s_own_addr_type, SCAN_MS, &dp, gap_cb, NULL);
    if (rc != 0) {
        ESP_LOGW(TAG, "ble_gap_disc rc=%d", rc);
        schedule_rescan();
        return;
    }
    set_state(BLE_CEN_SCANNING);
}

static void connect_best(void) {
    set_state(BLE_CEN_CONNECTING);
    const int rc = ble_gap_connect(s_own_addr_type, &s_best, 8000, NULL, gap_cb, NULL);
    if (rc != 0) {
        ESP_LOGW(TAG, "ble_gap_connect rc=%d", rc);
        schedule_rescan();
    }
}

// ---------------------------------------------------------------------------------------------
// GATT discovery -> pick characteristics -> find CCCD -> subscribe.
static bool uuid_is16(const ble_uuid_any_t *u, uint16_t v) {
    return u->u.type == BLE_UUID_TYPE_16 && u->u16.value == v;
}

static int svc_pref(const svc_t *s) {
    if (uuid_is16(&s->uuid, 0xFFF0)) return 4;
    if (uuid_is16(&s->uuid, 0xFFE0)) return 4;
    if (uuid_is16(&s->uuid, 0x18F0)) return 4;
    if (s->uuid.u.type == BLE_UUID_TYPE_128) return 3; // e.g. Nordic UART
    if (uuid_is16(&s->uuid, 0x1800) || uuid_is16(&s->uuid, 0x1801) || uuid_is16(&s->uuid, 0x180A)) return 0;
    return 2;
}

static int dsc_cb(uint16_t conn, const struct ble_gatt_error *error, uint16_t chr_val, const struct ble_gatt_dsc *dsc, void *arg);

static void fail_link(const char *why) {
    ESP_LOGW(TAG, "discovery failed: %s", why);
    drop_link();
}

static int sub_cb(uint16_t conn, const struct ble_gatt_error *error, struct ble_gatt_attr *attr, void *arg) {
    (void)conn; (void)attr; (void)arg;
    if (error->status != 0) {
        fail_link("CCCD write");
        return 0;
    }
    ESP_LOGI(TAG, "READY (mtu=%u notify=0x%04x write=0x%04x%s)", s_mtu, s_notify_val, s_write_val,
             s_write_no_rsp ? " no-rsp" : "");
    s_backoff_ms = 1000;
    s_generation++;
    set_state(BLE_CEN_READY);
    return 0;
}

static void subscribe(void) {
    const uint8_t v[2] = {s_notify_is_indicate ? 0x02 : 0x01, 0x00};
    const int rc = ble_gattc_write_flat(s_conn, s_cccd, v, sizeof(v), sub_cb, NULL);
    if (rc != 0) fail_link("CCCD write start");
}

static int dsc_cb(uint16_t conn, const struct ble_gatt_error *error, uint16_t chr_val, const struct ble_gatt_dsc *dsc, void *arg) {
    (void)conn; (void)chr_val; (void)arg;
    if (error->status == 0) {
        if (dsc->uuid.u.type == BLE_UUID_TYPE_16 && dsc->uuid.u16.value == 0x2902) s_cccd = dsc->handle;
    } else if (error->status == BLE_HS_EDONE) {
        if (s_cccd == 0) {
            // Many clones put the CCCD directly after the value handle even if it is not listed.
            s_cccd = s_notify_val + 1;
            ESP_LOGW(TAG, "CCCD not listed, guessing handle %u", s_cccd);
        }
        subscribe();
    } else {
        fail_link("descriptor discovery");
    }
    return 0;
}

static void select_and_subscribe(void) {
    int best_svc = -1, best_pref = 0;
    for (int i = 0; i < s_nsvc; ++i) {
        bool has_notify = false, has_write = false;
        for (int c = 0; c < s_nchr; ++c) {
            if (s_chrs[c].svc != i) continue;
            if (s_chrs[c].props & (BLE_GATT_CHR_PROP_NOTIFY | BLE_GATT_CHR_PROP_INDICATE)) has_notify = true;
            if (s_chrs[c].props & (BLE_GATT_CHR_PROP_WRITE | BLE_GATT_CHR_PROP_WRITE_NO_RSP)) has_write = true;
        }
        const int p = svc_pref(&s_svcs[i]);
        if (has_notify && has_write && p > best_pref) { best_pref = p; best_svc = i; }
    }
    if (best_svc < 0) { fail_link("no UART-like service"); return; }

    s_notify_val = s_write_val = 0;
    int notify_c = -1;
    for (int c = 0; c < s_nchr; ++c) {
        if (s_chrs[c].svc != best_svc) continue;
        const uint8_t p = s_chrs[c].props;
        if (notify_c < 0 && (p & BLE_GATT_CHR_PROP_NOTIFY)) notify_c = c;
    }
    if (notify_c < 0) {
        for (int c = 0; c < s_nchr; ++c)
            if (s_chrs[c].svc == best_svc && (s_chrs[c].props & BLE_GATT_CHR_PROP_INDICATE)) { notify_c = c; break; }
        s_notify_is_indicate = true;
    } else {
        s_notify_is_indicate = false;
    }
    s_notify_val = s_chrs[notify_c].val_handle;
    for (int c = 0; c < s_nchr; ++c) {
        if (s_chrs[c].svc != best_svc) continue;
        const uint8_t p = s_chrs[c].props;
        if (p & (BLE_GATT_CHR_PROP_WRITE | BLE_GATT_CHR_PROP_WRITE_NO_RSP)) {
            s_write_val = s_chrs[c].val_handle;
            s_write_no_rsp = (p & BLE_GATT_CHR_PROP_WRITE_NO_RSP) != 0;
            if (c != notify_c) break; // prefer a dedicated write char; same char is fine too
        }
    }
    // Descriptor search range: from the notify value handle to just before the next characteristic
    // definition in this service (or the service end).
    uint16_t end = s_svcs[best_svc].end;
    for (int c = 0; c < s_nchr; ++c)
        if (s_chrs[c].svc == best_svc && s_chrs[c].def_handle > s_notify_val && s_chrs[c].def_handle - 1 < end)
            end = s_chrs[c].def_handle - 1;
    s_cccd = 0;
    const int rc = ble_gattc_disc_all_dscs(s_conn, s_notify_val, end, dsc_cb, NULL);
    if (rc != 0) fail_link("dsc start");
}

static int chr_cb(uint16_t conn, const struct ble_gatt_error *error, const struct ble_gatt_chr *chr, void *arg);

static void next_service_chars(void) {
    while (s_svc_i < s_nsvc) {
        const svc_t *s = &s_svcs[s_svc_i];
        if (ble_gattc_disc_all_chrs(s_conn, s->start, s->end, chr_cb, NULL) == 0) return;
        ++s_svc_i;
    }
    select_and_subscribe();
}

static int chr_cb(uint16_t conn, const struct ble_gatt_error *error, const struct ble_gatt_chr *chr, void *arg) {
    (void)conn; (void)arg;
    if (error->status == 0) {
        if (s_nchr < MAX_CHRS) {
            chr_t *c = &s_chrs[s_nchr++];
            c->svc = (uint8_t)s_svc_i;
            c->def_handle = chr->def_handle;
            c->val_handle = chr->val_handle;
            c->props = chr->properties;
            c->uuid = chr->uuid;
        }
    } else if (error->status == BLE_HS_EDONE) {
        ++s_svc_i;
        next_service_chars();
    } else {
        fail_link("chr discovery");
    }
    return 0;
}

static int svc_cb(uint16_t conn, const struct ble_gatt_error *error, const struct ble_gatt_svc *svc, void *arg) {
    (void)conn; (void)arg;
    if (error->status == 0) {
        if (s_nsvc < MAX_SVCS) {
            s_svcs[s_nsvc].start = svc->start_handle;
            s_svcs[s_nsvc].end = svc->end_handle;
            s_svcs[s_nsvc].uuid = svc->uuid;
            ++s_nsvc;
        }
    } else if (error->status == BLE_HS_EDONE) {
        s_svc_i = 0;
        s_nchr = 0;
        next_service_chars();
    } else {
        fail_link("service discovery");
    }
    return 0;
}

static int mtu_cb(uint16_t conn, const struct ble_gatt_error *error, uint16_t mtu, void *arg) {
    (void)conn; (void)arg;
    if (error->status == 0) s_mtu = mtu;
    s_nsvc = 0;
    if (ble_gattc_disc_all_svcs(s_conn, svc_cb, NULL) != 0) fail_link("svc start");
    return 0;
}

// ---------------------------------------------------------------------------------------------
static int gap_cb(struct ble_gap_event *event, void *arg) {
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_DISC: {
        struct ble_hs_adv_fields f;
        if (ble_hs_adv_parse_fields(&f, event->disc.data, event->disc.length_data) != 0) return 0;
        const int score = score_adv(&event->disc, &f);
        log_adv(&event->disc, &f, score);
        if (score > s_best_score) {
            s_best_score = score;
            s_best = event->disc.addr;
            if (score >= 90) { // saved address / explicit hint: don't wait for the scan to time out
                ble_gap_disc_cancel();
                connect_best();
            }
        }
        return 0;
    }
    case BLE_GAP_EVENT_DISC_COMPLETE:
        if (s_state == BLE_CEN_SCANNING) {
            if (s_best_score > 0) connect_best();
            else schedule_rescan();
        }
        return 0;
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_conn = event->connect.conn_handle;
            s_mtu = 23;
            set_state(BLE_CEN_DISCOVERING);
            save_addr(&s_best);
            if (ble_gattc_exchange_mtu(s_conn, mtu_cb, NULL) != 0) mtu_cb(s_conn, &(struct ble_gatt_error){0}, 23, NULL);
        } else {
            ESP_LOGW(TAG, "connect failed status=%d", event->connect.status);
            schedule_rescan();
        }
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGW(TAG, "disconnected reason=%d", event->disconnect.reason);
        s_conn = BLE_HS_CONN_HANDLE_NONE;
        schedule_rescan();
        return 0;
    case BLE_GAP_EVENT_MTU:
        s_mtu = event->mtu.value;
        return 0;
    case BLE_GAP_EVENT_NOTIFY_RX: {
        uint8_t buf[128];
        const struct os_mbuf *om = event->notify_rx.om;
        uint16_t len = OS_MBUF_PKTLEN(om);
        if (len > sizeof(buf)) len = sizeof(buf);
        if (os_mbuf_copydata(om, 0, len, buf) == 0) xStreamBufferSend(s_rx, buf, len, 0);
        return 0;
    }
    default:
        return 0;
    }
}

static void on_sync(void) {
    ble_hs_id_infer_auto(0, &s_own_addr_type);
    ESP_LOGI(TAG, "host synced; saved adapter: %s", s_have_saved ? "yes" : "no");
    s_next_scan_ms = now_ms();
    set_state(BLE_CEN_IDLE);
}

static void host_task(void *p) {
    (void)p;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static void ctl_task(void *p) {
    (void)p;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(100));
        if (s_state == BLE_CEN_IDLE && ble_hs_synced() && (int32_t)(now_ms() - s_next_scan_ms) >= 0) start_scan();
    }
}

void ble_central_init(void) {
    s_rx = xStreamBufferCreate(1024, 1);
    load_saved_addr();
    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
    ble_hs_cfg.sm_bonding = 0;
    ble_svc_gap_device_name_set("PradoDash");
    nimble_port_freertos_init(host_task);
    xTaskCreate(ctl_task, "ble_ctl", 3072, NULL, 3, NULL);
}

ble_cen_state_t ble_central_state(void) { return s_state; }
uint32_t ble_central_generation(void) { return s_generation; }

int ble_central_write(const uint8_t *data, size_t len) {
    if (s_state != BLE_CEN_READY || s_write_val == 0) return -1;
    const size_t chunk = s_mtu > 3 ? (size_t)(s_mtu - 3) : 20;
    for (size_t off = 0; off < len;) {
        const size_t n = len - off < chunk ? len - off : chunk;
        const int rc = s_write_no_rsp ? ble_gattc_write_no_rsp_flat(s_conn, s_write_val, data + off, (uint16_t)n)
                                      : ble_gattc_write_flat(s_conn, s_write_val, data + off, (uint16_t)n, NULL, NULL);
        if (rc != 0) return rc;
        off += n;
    }
    return 0;
}

size_t ble_central_read(uint8_t *buf, size_t cap) { return xStreamBufferReceive(s_rx, buf, cap, 0); }
