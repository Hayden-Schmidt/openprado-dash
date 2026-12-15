// elm327 core <-> fake ELM327 emulator, with adapter replies delivered in small random chunks.
// Each quirk must be survived and the values must converge to the fake's ground truth.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../main/obd/elm327.h"
#include "../main/obd/transport_fake.h"

typedef struct {
    elm327_t e;
    fake_elm_t f;
    uint32_t now;
    uint32_t rng;
    bool frozen;       // true: simulation clock pinned so truth is a fixed target
    uint32_t pin_ms;
    char sent[16][16]; // distinct command texts seen (for protocol-form checks)
    unsigned nsent;
    FILE *capture;
} rig_t;

static uint32_t rnd(rig_t *r) {
    r->rng ^= r->rng << 13; r->rng ^= r->rng >> 17; r->rng ^= r->rng << 5;
    return r->rng;
}

static void log_cb(void *ctx, char dir, const char *line, uint32_t t) {
    rig_t *r = ctx;
    if (r->capture) fprintf(r->capture, "%c %u %s\n", dir, (unsigned)t, line);
    if (dir == 'T' && r->nsent < 16) {
        for (unsigned i = 0; i < r->nsent; i++) if (strcmp(r->sent[i], line) == 0) return;
        strncpy(r->sent[r->nsent++], line, 15);
    }
}

static void rig_start(rig_t *r, uint32_t quirks, uint32_t seed) {
    memset(r, 0, sizeof *r);
    r->rng = seed ? seed : 1;
    fake_elm_init(&r->f, quirks);
    elm327_init(&r->e);
    elm327_set_log_cb(&r->e, log_cb, r);
    elm327_reset(&r->e, r->now);
}

static void rig_step(rig_t *r) {
    uint8_t tx[32], rep[512];
    size_t n = elm327_next_tx(&r->e, tx, sizeof tx, r->now);
    if (n == 0) { r->now += 10; return; }
    fake_elm_set_time(&r->f, r->frozen ? r->pin_ms : r->now);
    size_t m = fake_elm_feed_cmd(&r->f, tx, n, rep, sizeof rep);
    r->now += r->f.latency_ms + 5;
    size_t off = 0;
    while (off < m) {
        size_t c = 1 + rnd(r) % 7;
        if (c > m - off) c = m - off;
        elm327_feed(&r->e, rep + off, c, r->now);
        off += c;
        r->now += 1;
    }
}

static void rig_run(rig_t *r, uint32_t ms) {
    uint32_t end = r->now + ms;
    while ((int32_t)(end - r->now) > 0) rig_step(r);
}

static vehicle_state_t snap(rig_t *r) { vehicle_state_t s; elm327_fill_state(&r->e, &s, r->now); return s; }

static void freeze(rig_t *r) { r->frozen = true; r->pin_ms = r->now; }

static void assert_converged(rig_t *r, bool expect_intake) {
    vehicle_state_t s = snap(r), t;
    fake_elm_set_time(&r->f, r->pin_ms);
    fake_elm_truth(&r->f, &t);
    assert(s.link == VEH_LINK_RUNNING && !s.stale);
    assert(s.rpm == t.rpm && s.speed_kph == t.speed_kph && s.coolant_c == t.coolant_c);
    assert(s.load_pct == t.load_pct && s.throttle_pct == t.throttle_pct && s.map_kpa == t.map_kpa);
    assert(s.batt_mv == t.batt_mv);
    assert(s.protocol == t.protocol);
    if (expect_intake) assert(s.intake_c == t.intake_c);
}

// Run until RUNNING, then freeze the sim, let it settle and compare to truth.
static void converge(rig_t *r, bool expect_intake) {
    rig_run(r, 20000);
    assert(snap(r).link == VEH_LINK_RUNNING);
    freeze(r);
    rig_run(r, 6000);
    assert_converged(r, expect_intake);
}

static bool saw(rig_t *r, const char *cmd) {
    for (unsigned i = 0; i < r->nsent; i++) if (strcmp(r->sent[i], cmd) == 0) return true;
    return false;
}

static rig_t g;

int main(void) {
    rig_t *r = &g;

    // ---- 1. clean CAN run, with capture for the replay tool ----
    rig_start(r, 0, 12345);
    r->capture = fopen("build/host/capture.log", "w");
    assert(r->capture);
    // while the simulation is moving: values stay inside the sim's envelope, sequence grows
    rig_run(r, 3000);
    vehicle_state_t a = snap(r);
    assert(a.link == VEH_LINK_RUNNING && a.rpm >= 850 && a.rpm <= 850 + 120 * 35);
    rig_run(r, 3000);
    vehicle_state_t b = snap(r);
    assert(b.sequence > a.sequence);
    freeze(r);
    rig_run(r, 4000);
    assert_converged(r, true);
    fclose(r->capture);
    r->capture = NULL;
    assert(elm327_protocol(&r->e) == '6');
    assert(elm327_pid_supported(&r->e, 0x0C) && elm327_pid_supported(&r->e, 0x42));
    assert(!elm327_pid_supported(&r->e, 0x02) && !elm327_pid_supported(&r->e, 0x0A));
    assert(snap(r).pid_count == 28);  // matches the fake's advertised list
    assert(elm327_errors(&r->e)->timeouts == 0 && elm327_errors(&r->e)->parse_err == 0);
    assert(saw(r, "010C1") && saw(r, "ATRV") && saw(r, "01051"));  // CAN: response-count digit
    assert(!saw(r, "0142") && !saw(r, "01061"));                     // only the polled PIDs

    // ---- 2. each quirk on its own ----
    rig_start(r, FAKE_Q_SEARCHING, 7); converge(r, true);
    rig_start(r, FAKE_Q_ATAT2_UNKNOWN, 8); converge(r, true);
    rig_start(r, FAKE_Q_GARBAGE, 9); converge(r, true);
    assert(elm327_errors(&r->e)->garbage > 0);
    rig_start(r, FAKE_Q_IGNORE_ATS, 10); converge(r, true);
    rig_start(r, FAKE_Q_SEARCHING | FAKE_Q_GARBAGE | FAKE_Q_ATAT2_UNKNOWN | FAKE_Q_IGNORE_ATS, 11);
    converge(r, true);

    // K-line: protocol 3, latency, plain requests (no CAN response-count digit)
    rig_start(r, FAKE_Q_KLINE_SLOW, 12); converge(r, true);
    assert(elm327_protocol(&r->e) == '3');
    assert(saw(r, "010C") && !saw(r, "010C1"));

    // truncated 0100 bitmap -> bitmap unknown -> default PIDs polled anyway
    rig_start(r, FAKE_Q_BAD_BITMAP, 13); converge(r, true);
    assert(elm327_supported_pid_bitmap(&r->e, 0) == 0 && !elm327_pid_supported(&r->e, 0x0C));
    assert(snap(r).pid_count == 0);

    // detection fails a few times (fewer than the retry limit)
    rig_start(r, 0, 14); r->f.unable_left = 3; converge(r, true);
    assert(elm327_errors(&r->e)->unable == 3);
    // ... and more than the limit: init falls back to ATZ and still gets there
    rig_start(r, 0, 15); r->f.unable_left = 7; converge(r, true);
    assert(elm327_errors(&r->e)->init_restarts >= 1);

    // ---- 3. NO DATA bursts and unsupported PIDs ----
    rig_start(r, 0, 16);
    rig_run(r, 4000);
    r->f.nodata_left = 4;           // short blip: nobody gets marked dead
    converge(r, true);
    assert(elm327_errors(&r->e)->no_data == 4 && elm327_errors(&r->e)->pid_dead == 0);

    rig_start(r, 0, 17);
    r->f.dead_pid = 0x0F;           // advertised but never answers: intake must be given up on
    converge(r, false);
    assert(elm327_errors(&r->e)->pid_dead == 1 && snap(r).intake_c == VEH_UNKNOWN_I16);
    unsigned no_data_before = elm327_errors(&r->e)->no_data;
    rig_run(r, 3000);
    assert(elm327_errors(&r->e)->no_data == no_data_before);   // no longer polled

    // ---- 4. adapter stops answering (timeouts) -> STALE -> recovery ----
    rig_start(r, 0, 18);
    rig_run(r, 4000);
    r->f.mute_left = 6;
    rig_run(r, 3000);
    assert(elm327_errors(&r->e)->timeouts >= 1);
    assert(snap(r).link == VEH_LINK_STALE && snap(r).stale);
    converge(r, true);

    // ---- 5. ignition off: STALE, re-init with backoff, then comes back ----
    rig_start(r, 0, 19);
    rig_run(r, 4000);
    r->f.ignition_off = true;
    rig_run(r, 2500);
    vehicle_state_t s = snap(r);
    assert(s.link == VEH_LINK_STALE && s.stale && s.rpm != VEH_UNKNOWN_U16);   // last values kept
    rig_run(r, 30000);
    assert(elm327_errors(&r->e)->reinits >= 1);
    assert(snap(r).link == VEH_LINK_STALE);
    r->f.ignition_off = false;
    converge(r, true);

    // ---- 6. mid-run reconnect ----
    rig_start(r, 0, 20);
    rig_run(r, 5000);
    assert(snap(r).link == VEH_LINK_RUNNING);
    // (a) new BLE connection to an adapter that was power cycled
    r->frozen = false;
    fake_elm_init(&r->f, FAKE_Q_SEARCHING);
    elm327_reset(&r->e, r->now);
    assert(snap(r).link == VEH_LINK_INIT && snap(r).rpm == VEH_UNKNOWN_U16);
    converge(r, true);
    // (b) reconnect where the adapter kept its state (echo off etc.): ATZ must still restore sync
    r->frozen = false;
    elm327_reset(&r->e, r->now);
    assert(snap(r).link == VEH_LINK_INIT);
    converge(r, true);

    // ---- 7. sequence is monotonic and only changes when something changed ----
    rig_start(r, 0, 21);
    rig_run(r, 5000);
    freeze(r);
    rig_run(r, 4000);
    uint32_t q1 = snap(r).sequence;
    rig_run(r, 1000);
    assert(snap(r).sequence == q1);   // nothing moves while the sim is pinned
    r->frozen = false;
    rig_run(r, 1000);
    assert(snap(r).sequence > q1);

    puts("fake_integration_test OK");
    return 0;
}
