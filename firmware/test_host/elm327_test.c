// Unit tests with hand-scripted adapter replies (no fake emulator).
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../main/obd/elm327.h"

static uint32_t now;
static elm327_t e;

static void feed(const char *s) { elm327_feed(&e, (const uint8_t *)s, strlen(s), now); }

// next command as text (without CR); "" if none
static const char *tx(void) {
    static char b[32];
    uint8_t raw[32];
    size_t n = elm327_next_tx(&e, raw, sizeof raw, now);
    if (n == 0) return "";
    assert(raw[n - 1] == '\r');
    memcpy(b, raw, n - 1);
    b[n - 1] = 0;
    return b;
}
static void expect(const char *cmd) {
    const char *t = tx();
    if (strcmp(t, cmd) != 0) { fprintf(stderr, "expected '%s' got '%s'\n", cmd, t); assert(0); }
}
static vehicle_state_t st(void) { vehicle_state_t s; elm327_fill_state(&e, &s, now); return s; }

static void log_cb(void *ctx, char dir, const char *line, uint32_t t) {
    (void)t;
    char *b = ctx;
    size_t n = strlen(b);
    assert(n + strlen(line) + 4 < 512);
    b[n++] = dir; b[n++] = ':';
    strcpy(b + n, line);
    strcat(b, ";");
}

static void init_through_detect(const char *bitmap_reply, char proto_reply) {
    now = 0;
    elm327_init(&e);
    assert(st().link == VEH_LINK_IDLE);
    elm327_reset(&e, now);
    assert(st().link == VEH_LINK_INIT);
    expect("ATZ"); assert(*tx() == 0);       // only one command in flight
    feed("ATZ\r\r\rELM327 v1.5\r\r>");
    expect("ATE0"); feed("ATE0\rOK\r\r>");
    expect("ATL0"); feed("OK\r>");
    expect("ATS0"); feed("OK\r>");
    expect("ATH0"); feed("OK\r>");
    expect("ATAT2"); feed("?\r>");           // tolerated
    expect("ATSP0"); feed("OK\r>");
    expect("0100"); feed(bitmap_reply);
    expect("ATDPN"); { char r[8] = {'A', proto_reply, '\r', '>', 0}; feed(r); }
}

int main(void) {
    // ---- CAN happy path, messy framing ----
    init_through_detect("0100\rSEARCHING...\r4100BE3FA813\r\r>", '6');
    assert(elm327_protocol(&e) == '6');
    assert(elm327_supported_pid_bitmap(&e, 0) == 0xBE3FA813u);
    assert(elm327_pid_supported(&e, 0x0C) && elm327_pid_supported(&e, 0x05) && !elm327_pid_supported(&e, 0x02));
    expect("01201"); feed("41 20 80 00 00 01 \r\n\r\n>");   // spaces, LF, lowercase-free
    expect("01401"); feed("41 40 44 00 00 00 \r\r>");
    assert(elm327_pid_supported(&e, 0x21) && elm327_pid_supported(&e, 0x42) && !elm327_pid_supported(&e, 0x43));
    expect("ATRV"); feed("12.6V\r\r>");
    assert(st().batt_mv == 12600 && st().link == VEH_LINK_RUNNING && st().protocol == '6');
    assert(st().pid_count > 10);
    // fast lane: CAN gets the response-count digit
    expect("010C1");
    uint32_t seq0 = st().sequence;
    feed("41 0C 1A F8 \r\r>");
    assert(st().rpm == 1726 && st().sequence > seq0);
    expect("010D1"); feed("410d3c\r>");               // lowercase hex
    assert(st().speed_kph == 60);
    expect("01051"); feed("41 05 82 \r\r>");
    assert(st().coolant_c == 90);
    expect("010C1"); feed("7E8 04 41 0C 0F A0 \r>");      // ATH1-style header must not matter
    assert(st().rpm == 1000);
    expect("010D1"); feed("4100\r>");                     // wrong PID echoed -> parse error
    assert(elm327_errors(&e)->parse_err == 1 && st().speed_kph == 60);
    expect("01041"); feed("NO DATA\r\r>");
    assert(elm327_errors(&e)->no_data == 1 && st().load_pct == VEH_UNKNOWN_U16);
    assert(st().err_count == 2);

    // ---- staleness: nothing valid for >= 2000 ms ----
    now += 1000; assert(st().link == VEH_LINK_RUNNING && !st().stale);
    uint32_t sq = st().sequence;
    now += 1500;
    assert(st().link == VEH_LINK_STALE && st().stale && st().rpm == 1000);  // values kept, greyed
    assert(st().sequence != sq);

    // ---- timeout path: no prompt ever arrives ----
    (void)tx();                                  // sends a new command (previous completed)
    now += 1600;
    (void)tx();
    assert(elm327_errors(&e)->timeouts == 1);

    // ---- mid-run reset restarts init and forgets values ----
    elm327_reset(&e, now);
    assert(st().link == VEH_LINK_INIT && st().rpm == VEH_UNKNOWN_U16 && elm327_protocol(&e) == 0);
    expect("ATZ");

    // ---- non-CAN: plain requests, protocol '3' ----
    init_through_detect("4100 98 18 80 00\r>", '3');
    assert(elm327_protocol(&e) == '3');
    expect("ATRV"); feed("OK?\r>"); expect("ATRV"); feed("OK?\r>");   // garbage: retried, then tolerated
    expect("010C"); feed("41 0C 00 40 \r>");
    assert(st().rpm == 16);

    // ---- garbage / NUL / overflow robustness ----
    expect("010D");
    {
        uint8_t junk[300];
        memset(junk, 'A', sizeof junk);
        junk[10] = 0; junk[20] = 0xFF; junk[30] = 0x07;
        elm327_feed(&e, junk, sizeof junk, now);       // no CR: overflows the line buffer
        feed("\r");
        assert(elm327_errors(&e)->overflow >= 1 && elm327_errors(&e)->garbage >= 2);
        feed("41 0D 2A\r>");
        assert(st().speed_kph == 42);
    }

    // ---- UNABLE TO CONNECT x5 on detect -> fall back to ATZ ----
    now = 100000;
    elm327_init(&e); elm327_reset(&e, now);
    expect("ATZ"); feed("ELM327 v2.1\r>");
    expect("ATE0"); feed("OK\r>"); expect("ATL0"); feed("OK\r>"); expect("ATS0"); feed("OK\r>");
    expect("ATH0"); feed("OK\r>"); expect("ATAT2"); feed("OK\r>"); expect("ATSP0"); feed("OK\r>");
    for (int i = 0; i < 5; i++) {
        now += 400;
        expect("0100"); feed("SEARCHING...\rUNABLE TO CONNECT\r\r>");
    }
    assert(elm327_errors(&e)->unable == 5 && elm327_errors(&e)->init_restarts == 1);
    assert(*tx() == 0);                  // backoff before the next ATZ
    now += 600;
    expect("ATZ");
    assert(st().link == VEH_LINK_INIT);

    // ---- SEARCHING extends the timeout to 4000 ms ----
    now += 10; feed("ELM327\r>");
    expect("ATE0"); feed("OK\r>"); expect("ATL0"); feed("OK\r>"); expect("ATS0"); feed("OK\r>");
    expect("ATH0"); feed("OK\r>"); expect("ATAT2"); feed("OK\r>"); expect("ATSP0"); feed("OK\r>");
    expect("0100");
    now += 1000; feed("SEARCHING...\r");
    now += 3000; assert(*tx() == 0);     // 3 s after SEARCHING: still waiting
    now += 1100; (void)tx();             // past 4 s: timed out, retry pending
    assert(elm327_errors(&e)->timeouts == 1);

    // ---- log callback sees T and R lines ----
    {
        static char lg[512];
        lg[0] = 0;
        elm327_init(&e);
        elm327_set_log_cb(&e, log_cb, lg);
        elm327_reset(&e, 0);
        now = 0;
        expect("ATZ"); feed("ELM327 v1.5\r>");
        assert(strstr(lg, "T:ATZ;") && strstr(lg, "R:ELM327V1.5;") && strstr(lg, "R:>;"));
    }
    puts("elm327_test OK");
    return 0;
}
