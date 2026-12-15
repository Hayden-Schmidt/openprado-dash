#pragma once
// Scripted fake ELM327 emulator. Used by host tests and reusable on device as the "elm_sim"
// desk rig (feed it the bytes the core would send over BLE, push its reply back into
// elm327_feed). Models a Toyota 1GR-FE on CAN 11/500 (protocol 6) with a driving simulation.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../vehicle_state.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    FAKE_Q_SEARCHING = 1u << 0,    // first 01xx after ATSP0 replies "SEARCHING..." first
    FAKE_Q_ATAT2_UNKNOWN = 1u << 1,// ATAT2 -> '?'
    FAKE_Q_GARBAGE = 1u << 2,      // junk bytes (incl NUL) before every reply
    FAKE_Q_IGNORE_ATS = 1u << 3,   // clone that keeps spaces on despite ATS0
    FAKE_Q_KLINE_SLOW = 1u << 4,   // ISO 9141 (protocol 3), latency on every reply
    FAKE_Q_BAD_BITMAP = 1u << 5,   // 0100 reply carries a truncated bitmap
};

typedef struct {
    uint32_t quirks;
    uint32_t time_ms;          // simulation clock (fake_elm_set_time)
    bool echo, spaces, linefeed, headers;
    bool proto_found, searching_done;
    bool ignition_off;         // ECU silent: NO DATA / UNABLE TO CONNECT
    unsigned unable_left;      // next N detection attempts answer UNABLE TO CONNECT
    unsigned nodata_left;      // next N PID requests answer NO DATA
    unsigned mute_left;        // next N commands get no reply at all (timeout)
    int16_t dead_pid;          // PID advertised in bitmap but answering NO DATA, -1 none
    uint32_t latency_ms;       // out: how long the last reply would take on a real adapter
    uint32_t commands;         // count of commands processed
    char cmd[24];              // partial command accumulator (feed may be chunked)
    uint8_t cmd_len;
} fake_elm_t;

void fake_elm_init(fake_elm_t *f, uint32_t quirks);
void fake_elm_set_time(fake_elm_t *f, uint32_t now_ms);
// Feed command bytes (any chunking; commands end with '\r'). Reply bytes (incl echo only
// when ATE1 and the '>' prompt) are written to out, truncated at cap. Returns bytes written.
size_t fake_elm_feed_cmd(fake_elm_t *f, const uint8_t *in, size_t len, uint8_t *out, size_t cap);
// Ground truth at the current fake time, in vehicle_state_t units (what the core must converge to).
void fake_elm_truth(const fake_elm_t *f, vehicle_state_t *out);

#ifdef __cplusplus
}
#endif
