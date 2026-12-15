#pragma once
// Sans-IO ELM327 / OBD-II core. Pure C11, no heap, no OS, no FPU: time is injected as
// uint32_t now_ms (wrap-safe), bytes in via elm327_feed(), bytes out via elm327_next_tx().
// Exactly one command is in flight; it completes on the '>' prompt or a timeout.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../vehicle_state.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ELM327_LINE_MAX 80
#define ELM327_CMD_MAX 16
#define ELM327_RESP_MAX 64
#define ELM327_TXT_MAX 24
#define ELM327_POLL_ITEMS 8

typedef struct {
    uint32_t timeouts;      // commands that hit the timeout
    uint32_t no_data;       // NO DATA replies
    uint32_t unable;        // UNABLE TO CONNECT
    uint32_t bus_err;       // BUS INIT: ERROR, CAN ERROR, BUS BUSY, ...
    uint32_t unknown_cmd;   // '?' replies
    uint32_t parse_err;     // reply without usable data for the request
    uint32_t overflow;      // line / response buffer overflows
    uint32_t garbage;       // non-printable bytes dropped
    uint32_t init_restarts; // init fell back to ATZ
    uint32_t reinits;       // re-init after the bus went silent
    uint32_t pid_dead;      // PIDs marked unsupported after repeated failures
} elm327_errors_t;

// raw traffic capture: dir 'T' (sent) or 'R' (received line; ">" for the prompt)
typedef void (*elm327_log_cb_t)(void *ctx, char dir, const char *line, uint32_t t);

typedef struct {
    // line assembler
    char line[ELM327_LINE_MAX + 1];
    uint8_t line_len;
    bool line_ovf;
    // in-flight command
    char cmd[ELM327_CMD_MAX];
    uint8_t cmd_len;
    bool inflight;
    uint8_t cmd_pid;      // PID being requested (0 for AT commands)
    int8_t cmd_item;      // poll item index or -1
    uint32_t sent_ms, timeout_ms, not_before_ms;
    // response accumulator for the in-flight command
    uint8_t resp[ELM327_RESP_MAX];
    uint8_t resp_len;
    char txt[ELM327_TXT_MAX];
    uint8_t txt_len;
    uint16_t flags;
    // init / poll state machine
    bool started;
    bool polling;
    uint8_t step, step_tries;
    uint8_t init_restart_n, reinit_streak;
    char protocol;        // ATDPN char or 0
    uint32_t bitmap[3];   // 0100 / 0120 / 0140
    uint8_t bitmap_known; // bit n set -> bitmap[n] valid
    uint8_t poll_pos, slow_idx;
    uint32_t cycle_no;
    uint8_t fail[ELM327_POLL_ITEMS];
    uint16_t dead;        // bit per poll item
    uint32_t poll_start_ms, last_valid_ms;
    bool valid_since_poll, reinit_after_stale;
    // outputs
    vehicle_state_t st;   // values only; link/stale/sequence derived
    uint32_t seq;
    uint8_t last_link;
    uint32_t err_at_reset;
    elm327_errors_t errors;
    elm327_log_cb_t log_cb;
    void *log_ctx;
} elm327_t;

void elm327_init(elm327_t *e);                       // zero state; link IDLE until reset
void elm327_reset(elm327_t *e, uint32_t now_ms);     // call on each (re)connect: restarts init
void elm327_feed(elm327_t *e, const uint8_t *data, size_t len, uint32_t now_ms);
// Returns length of next command (incl. trailing '\r') written to buf, 0 if nothing to send now.
size_t elm327_next_tx(elm327_t *e, uint8_t *buf, size_t cap, uint32_t now_ms);
void elm327_fill_state(const elm327_t *e, vehicle_state_t *out, uint32_t now_ms);

char elm327_protocol(const elm327_t *e);             // ATDPN char ('6'), 0 if unknown
// range 0..2 = bitmaps for PIDs 01-20, 21-40, 41-60 (MSB = first PID). 0 if unknown.
uint32_t elm327_supported_pid_bitmap(const elm327_t *e, uint8_t range);
// true only if the car's bitmap is known and reports pid supported
bool elm327_pid_supported(const elm327_t *e, uint8_t pid);
const elm327_errors_t *elm327_errors(const elm327_t *e);
void elm327_set_log_cb(elm327_t *e, elm327_log_cb_t cb, void *ctx);

#ifdef __cplusplus
}
#endif
