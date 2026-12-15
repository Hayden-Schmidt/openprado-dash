#include "elm327.h"

#include <string.h>

#include "pid_table.h"

// ---- tunables -------------------------------------------------------------------------
#define T_CMD_MS 1500u       // normal command timeout
#define T_DETECT_MS 4000u    // first 0100 / any SEARCHING...
#define T_ATZ_MS 3000u       // ATZ resets the chip; clones can take >1.5 s to banner
#define STALE_MS 2000u
#define SILENT_MS 5000u      // no valid PID data this long while polling -> re-init
#define DEAD_AFTER 5u        // consecutive failures before a PID is marked unsupported
#define BUS_ALIVE_MS 3000u   // "other PIDs still answering" window for the dead-PID rule
#define ATRV_EVERY 8u        // one ATRV per this many cycles

enum { F_OK = 1, F_Q = 2, F_NODATA = 4, F_UNABLE = 8, F_BUSERR = 16, F_SEARCH = 32, F_BANNER = 64 };

enum { ST_ATZ, ST_ATE0, ST_ATL0, ST_ATS0, ST_ATH0, ST_ATAT2, ST_ATSP0, ST_DETECT, ST_ATDPN,
       ST_BM1, ST_BM2, ST_ATRV, ST_COUNT };

static const char *const k_at[] = {"ATZ", "ATE0", "ATL0", "ATS0", "ATH0", "ATAT2", "ATSP0"};

// poll items: fast lane first, then the slow lane, ATRV last (adapter-local, not ECU data)
enum { I_RPM, I_SPD, I_COOLANT, I_LOAD, I_THROTTLE, I_INTAKE, I_MAP, I_ATRV };
static const uint8_t k_item_pid[ELM327_POLL_ITEMS] = {0x0C, 0x0D, 0x05, 0x04, 0x11, 0x0F, 0x0B, 0x00};
static const uint8_t k_slow[] = {I_COOLANT, I_LOAD, I_THROTTLE, I_INTAKE, I_MAP};
#define N_SLOW (sizeof k_slow / sizeof k_slow[0])

// ---- helpers --------------------------------------------------------------------------
static bool is_can(char p) { return p >= '6' && p <= '9'; }
static bool is_hex(char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'); }
static uint8_t hexv(char c) { return (uint8_t)(c <= '9' ? c - '0' : c - 'A' + 10); }
static bool elapsed(uint32_t now, uint32_t since, uint32_t span) { return (uint32_t)(now - since) >= span; }

static void logline(const elm327_t *e, char dir, const char *s, uint32_t t) {
    if (e->log_cb) e->log_cb(e->log_ctx, dir, s, t);
}

static void set_sentinels(vehicle_state_t *s) {
    memset(s, 0, sizeof *s);
    s->rpm = s->speed_kph = s->load_pct = s->throttle_pct = s->map_kpa = s->batt_mv = VEH_UNKNOWN_U16;
    s->coolant_c = s->intake_c = VEH_UNKNOWN_I16;
}

void elm327_init(elm327_t *e) {
    memset(e, 0, sizeof *e);
    set_sentinels(&e->st);
    e->last_link = VEH_LINK_IDLE;
    e->cmd_item = -1;
}

// ("?" is excluded: clones answer it to ATAT2 as a matter of course)
static uint32_t err_sum(const elm327_errors_t *r) {
    return r->timeouts + r->no_data + r->unable + r->bus_err + r->parse_err + r->overflow;
}

void elm327_reset(elm327_t *e, uint32_t now_ms) {
    elm327_log_cb_t cb = e->log_cb;
    void *ctx = e->log_ctx;
    elm327_errors_t errs = e->errors;
    uint32_t seq = e->seq + 1;  // values just went unknown: that is a change
    elm327_init(e);
    e->log_cb = cb;
    e->log_ctx = ctx;
    e->errors = errs;
    e->err_at_reset = err_sum(&errs);
    e->seq = seq;
    e->started = true;
    e->not_before_ms = now_ms;
    e->last_link = VEH_LINK_INIT;
}

char elm327_protocol(const elm327_t *e) { return e->protocol; }

uint32_t elm327_supported_pid_bitmap(const elm327_t *e, uint8_t range) {
    if (range > 2 || !(e->bitmap_known & (1u << range))) return 0;
    return e->bitmap[range];
}

bool elm327_pid_supported(const elm327_t *e, uint8_t pid) {
    if (pid == 0) return false;
    uint8_t range = (uint8_t)((pid - 1u) / 32u);
    if (range > 2) return false;
    return (elm327_supported_pid_bitmap(e, range) >> (31u - (pid - 1u) % 32u)) & 1u;
}

// Unknown bitmap -> optimistic (poll the defaults); known bitmap -> trust it.
static bool pid_eligible(const elm327_t *e, uint8_t pid) {
    uint8_t range = (uint8_t)((pid - 1u) / 32u);
    if (range > 2 || !(e->bitmap_known & (1u << range))) return true;
    return elm327_pid_supported(e, pid);
}

const elm327_errors_t *elm327_errors(const elm327_t *e) { return &e->errors; }

void elm327_set_log_cb(elm327_t *e, elm327_log_cb_t cb, void *ctx) {
    e->log_cb = cb;
    e->log_ctx = ctx;
}

// ---- link / output --------------------------------------------------------------------
static uint32_t activity_ref(const elm327_t *e) {
    return e->valid_since_poll ? e->last_valid_ms : e->poll_start_ms;
}

static uint8_t compute_link(const elm327_t *e, uint32_t now) {
    if (!e->started) return VEH_LINK_IDLE;
    if (!e->polling) return e->reinit_after_stale ? VEH_LINK_STALE : VEH_LINK_INIT;
    if (!e->valid_since_poll && e->reinit_after_stale) return VEH_LINK_STALE;
    return elapsed(now, activity_ref(e), STALE_MS) ? VEH_LINK_STALE : VEH_LINK_RUNNING;
}

static void update_link(elm327_t *e, uint32_t now) {
    uint8_t l = compute_link(e, now);
    if (l != e->last_link) { e->last_link = l; e->seq++; }
}

void elm327_fill_state(const elm327_t *e, vehicle_state_t *out, uint32_t now_ms) {
    uint8_t l = compute_link(e, now_ms);
    *out = e->st;
    out->link = l;
    out->stale = (l == VEH_LINK_STALE);
    out->sequence = e->seq + (l != e->last_link ? 1u : 0u);
    out->protocol = e->protocol;
    unsigned cnt = 0;
    for (unsigned r = 0; r < 3; r++) {
        if (!(e->bitmap_known & (1u << r))) continue;
        uint32_t b = e->bitmap[r] & ~1u;  // bit 0 = "next range supported" pointer, not a PID
        while (b) { cnt += b & 1u; b >>= 1; }
    }
    out->pid_count = (uint8_t)cnt;
    uint32_t errs = err_sum(&e->errors) - e->err_at_reset;
    out->err_count = (uint16_t)(errs > 0xFFFFu ? 0xFFFFu : errs);
}

static void store(elm327_t *e, int item, int32_t v) {
    vehicle_state_t *s = &e->st;
    uint16_t u = (uint16_t)(v < 0 ? 0 : v > 0xFFFE ? 0xFFFE : v);
    int16_t i = (int16_t)(v < -32767 ? -32767 : v > 32767 ? 32767 : v);
    bool ch = false;
    switch (item) {
    case I_RPM: ch = s->rpm != u; s->rpm = u; break;
    case I_SPD: ch = s->speed_kph != u; s->speed_kph = u; break;
    case I_COOLANT: ch = s->coolant_c != i; s->coolant_c = i; break;
    case I_LOAD: ch = s->load_pct != u; s->load_pct = u; break;
    case I_THROTTLE: ch = s->throttle_pct != u; s->throttle_pct = u; break;
    case I_INTAKE: ch = s->intake_c != i; s->intake_c = i; break;
    case I_MAP: ch = s->map_kpa != u; s->map_kpa = u; break;
    case I_ATRV: ch = s->batt_mv != u; s->batt_mv = u; break;
    default: break;
    }
    if (ch) e->seq++;
}

// ---- state machine --------------------------------------------------------------------
static uint32_t backoff(uint8_t n, uint32_t base, uint32_t cap) {
    uint32_t v = base << (n > 4 ? 4 : n);
    return v > cap ? cap : v;
}

static void restart_init(elm327_t *e, uint32_t now) {
    e->errors.init_restarts++;
    e->step = ST_ATZ;
    e->step_tries = 0;
    e->bitmap_known = 0;
    e->not_before_ms = now + backoff(e->init_restart_n, 500, 8000);
    if (e->init_restart_n < 255) e->init_restart_n++;
}

static void begin_reinit(elm327_t *e, uint32_t now) {
    e->errors.reinits++;
    e->polling = false;
    e->reinit_after_stale = true;
    e->step = ST_ATZ;
    e->step_tries = 0;
    e->bitmap_known = 0;
    e->not_before_ms = now + backoff(e->reinit_streak, 1000, 15000);
    if (e->reinit_streak < 255) e->reinit_streak++;
}

static void enter_poll(elm327_t *e, uint32_t now) {
    e->polling = true;
    e->poll_pos = 0;
    e->slow_idx = 0;
    e->cycle_no = 0;
    memset(e->fail, 0, sizeof e->fail);
    e->dead = 0;
    e->poll_start_ms = now;
    e->valid_since_poll = false;
    e->init_restart_n = 0;
}

static void advance_step(elm327_t *e, uint32_t now) {
    e->step_tries = 0;
    for (;;) {
        e->step++;
        // 0120/0140 only exist when the previous bitmap points at them (LSB set)
        if (e->step == ST_BM1 && !((e->bitmap_known & 1u) && (e->bitmap[0] & 1u))) continue;
        if (e->step == ST_BM2 && !((e->bitmap_known & 2u) && (e->bitmap[1] & 1u))) continue;
        break;
    }
    if (e->step >= ST_COUNT) enter_poll(e, now);
}

static bool step_tolerant(uint8_t s) {
    return s == ST_ATAT2 || s == ST_ATDPN || s == ST_BM1 || s == ST_BM2 || s == ST_ATRV;
}
static uint8_t step_max_tries(uint8_t s) {
    return s == ST_DETECT ? 5 : step_tolerant(s) ? 2 : 3;
}

static void init_complete(elm327_t *e, uint32_t now, bool timed_out) {
    bool ok = false;
    const uint8_t *d;
    size_t av;
    switch (e->step) {
    case ST_ATZ:  // clones vary ("ELM327 v1.5", "ELM327v2.1", odd banners): any text will do
        ok = !timed_out && ((e->flags & F_BANNER) || e->txt_len > 0);
        break;
    case ST_ATE0: case ST_ATL0: case ST_ATS0: case ST_ATH0: case ST_ATSP0:
        ok = (e->flags & F_OK) != 0;
        break;
    case ST_ATAT2:  // many clones answer '?'; harmless
        ok = !timed_out;
        break;
    case ST_DETECT:
        // Marker alone counts as "bus found"; a truncated bitmap just leaves it unknown so
        // the default PIDs get polled.
        ok = pid_find_marker(e->resp, e->resp_len, 0x00, &d, &av);
        if (ok && av >= 4) { e->bitmap[0] = pid_bitmap_from_bytes(d); e->bitmap_known |= 1u; }
        break;
    case ST_ATDPN: {
        const char *p = e->txt;
        if (e->txt_len >= 2 && p[0] == 'A') p++;  // "A6" = auto-detected protocol 6
        char c = *p;
        if (e->txt_len > 0 && ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'C'))) { e->protocol = c; ok = true; }
        break;
    }
    case ST_BM1: case ST_BM2: {
        uint8_t r = (uint8_t)(e->step == ST_BM1 ? 1 : 2);
        ok = pid_find_marker(e->resp, e->resp_len, (uint8_t)(r * 0x20), &d, &av);
        if (ok && av >= 4) { e->bitmap[r] = pid_bitmap_from_bytes(d); e->bitmap_known |= (uint8_t)(1u << r); }
        break;
    }
    case ST_ATRV: {
        int32_t mv;
        ok = pid_parse_atrv(e->txt, &mv);
        if (ok) store(e, I_ATRV, mv);
        break;
    }
    default: break;
    }
    if (ok) { advance_step(e, now); return; }
    if (++e->step_tries >= step_max_tries(e->step)) {
        if (step_tolerant(e->step)) advance_step(e, now);
        else restart_init(e, now);
    } else if (e->step == ST_DETECT) {
        e->not_before_ms = now + 300;  // ECU may still be waking; don't hammer it
    }
}

static void poll_complete(elm327_t *e, uint32_t now) {
    int item = e->cmd_item;
    if (item < 0) return;
    bool ok = false;
    if (item == I_ATRV) {
        int32_t mv;
        ok = pid_parse_atrv(e->txt, &mv);
        if (ok) store(e, item, mv);  // adapter-local: does NOT count as ECU activity
    } else {
        const uint8_t *d;
        size_t dl;
        int32_t v;
        if (pid_find_response(e->resp, e->resp_len, k_item_pid[item], &d, &dl) &&
            pid_decode(k_item_pid[item], d, dl, &v)) {
            ok = true;
            store(e, item, v);
            e->last_valid_ms = now;
            e->valid_since_poll = true;
            e->reinit_after_stale = false;
            e->reinit_streak = 0;
        }
    }
    if (ok) { e->fail[item] = 0; return; }
    if (!(e->flags & (F_NODATA | F_UNABLE | F_BUSERR | F_Q))) e->errors.parse_err++;
    if (e->fail[item] < 255) e->fail[item]++;
    // Only blame the PID if the rest of the bus still answers; otherwise it is the car
    // (ignition off) and the silence timer handles it.
    bool alive = item == I_ATRV ||
                 (e->valid_since_poll && !elapsed(now, e->last_valid_ms, BUS_ALIVE_MS));
    if (e->fail[item] >= DEAD_AFTER && alive && !(e->dead & (1u << item))) {
        e->dead |= (uint16_t)(1u << item);
        e->errors.pid_dead++;
    }
}

static void complete(elm327_t *e, uint32_t now, bool timed_out) {
    e->inflight = false;
    if (timed_out) {
        e->errors.timeouts++;
        // a late reply to this command may still be on the wire; let it drain
        uint32_t nb = now + 200;
        if ((int32_t)(nb - e->not_before_ms) > 0) e->not_before_ms = nb;
    }
    if (e->flags & F_NODATA) e->errors.no_data++;
    if (e->flags & F_UNABLE) e->errors.unable++;
    if (e->flags & F_BUSERR) e->errors.bus_err++;
    if (e->flags & F_Q) e->errors.unknown_cmd++;
    if (e->polling) poll_complete(e, now);
    else init_complete(e, now, timed_out);
    update_link(e, now);
}

// ---- RX -------------------------------------------------------------------------------
static void process_line(elm327_t *e, uint32_t now) {
    e->line[e->line_len] = 0;
    size_t n = e->line_len;
    const char *s = e->line;
    if (n == 0) return;
    logline(e, 'R', s, now);
    if (!e->inflight) return;                                   // stray / late data
    if (n == e->cmd_len && memcmp(s, e->cmd, n) == 0) return;   // echo (ATE1 / before ATE0)
    if (n >= 2 && is_hex(s[0]) && s[1] == ':') { s += 2; n -= 2; }  // multi-frame "0:" prefix
    if (n == 0) return;
    if (e->txt_len == 0) {
        size_t c = n < ELM327_TXT_MAX - 1 ? n : ELM327_TXT_MAX - 1;
        memcpy(e->txt, s, c);
        e->txt[c] = 0;
        e->txt_len = (uint8_t)c;
    }
    bool hex = true;
    for (size_t i = 0; i < n; i++) if (!is_hex(s[i])) { hex = false; break; }
    if (hex) {
        // An odd digit count means an 11-bit CAN header ("7E8 ...", ATH1): treat the first
        // nibble as a zero-padded byte so the rest stays byte-aligned.
        size_t i = 0;
        while (i < n) {
            uint8_t v;
            if (i == 0 && (n & 1u)) { v = hexv(s[0]); i = 1; }
            else { v = (uint8_t)((hexv(s[i]) << 4) | hexv(s[i + 1])); i += 2; }
            if (e->resp_len >= ELM327_RESP_MAX) { e->errors.overflow++; break; }
            e->resp[e->resp_len++] = v;
        }
        return;
    }
    if (n == 2 && s[0] == 'O' && s[1] == 'K') e->flags |= F_OK;
    else if (n == 1 && s[0] == '?') e->flags |= F_Q;
    else if (strstr(s, "NODATA")) e->flags |= F_NODATA;
    else if (strstr(s, "UNABLETOCONNECT")) e->flags |= F_UNABLE;
    else if (strstr(s, "ERROR") || strstr(s, "BUSBUSY") || strstr(s, "STOPPED")) e->flags |= F_BUSERR;
    else if (strstr(s, "SEARCHING") || strstr(s, "BUSINIT")) {
        e->flags |= F_SEARCH;
        // protocol search can take seconds: restart the clock with the long timeout
        e->timeout_ms = T_DETECT_MS;
        e->sent_ms = now;
    } else if (strstr(s, "ELM")) e->flags |= F_BANNER;
}

static void end_line(elm327_t *e, uint32_t now) {
    if (e->line_ovf) { e->errors.overflow++; }
    else process_line(e, now);
    e->line_len = 0;
    e->line_ovf = false;
}

void elm327_feed(elm327_t *e, const uint8_t *data, size_t len, uint32_t now) {
    if (!data) return;
    for (size_t i = 0; i < len; i++) {
        uint8_t c = data[i];
        if (c == 0 || c == '\n') continue;          // NUL padding / LF (ATL1)
        if (c == '\r') { end_line(e, now); continue; }
        if (c == '>') {
            end_line(e, now);
            logline(e, 'R', ">", now);
            if (e->inflight) complete(e, now, false);
            continue;
        }
        if (c == ' ' || c == '\t') continue;        // ATS1 spacing is irrelevant to us
        if (c < 0x20 || c > 0x7E) { e->errors.garbage++; continue; }
        if (c >= 'a' && c <= 'z') c = (uint8_t)(c - 'a' + 'A');
        if (e->line_len < ELM327_LINE_MAX) e->line[e->line_len++] = (char)c;
        else e->line_ovf = true;
    }
    update_link(e, now);
}

// ---- TX -------------------------------------------------------------------------------
static int choose_poll(elm327_t *e) {
    for (int guard = 0; guard < 8; guard++) {
        int item;
        if (e->poll_pos == 0) item = I_RPM;
        else if (e->poll_pos == 1) item = I_SPD;
        else if (e->cycle_no % ATRV_EVERY == ATRV_EVERY - 1) item = I_ATRV;
        else { item = k_slow[e->slow_idx]; e->slow_idx = (uint8_t)((e->slow_idx + 1) % N_SLOW); }
        if (++e->poll_pos == 3) { e->poll_pos = 0; e->cycle_no++; }
        if (e->dead & (1u << item)) continue;
        if (item == I_ATRV || pid_eligible(e, k_item_pid[item])) return item;
    }
    return -1;
}

static size_t put_pid(char *dst, uint8_t pid, bool suffix) {
    static const char hx[] = "0123456789ABCDEF";
    dst[0] = '0'; dst[1] = '1';
    dst[2] = hx[pid >> 4]; dst[3] = hx[pid & 15];
    if (suffix) { dst[4] = '1'; return 5; }  // "expect 1 response": faster on CAN
    return 4;
}

size_t elm327_next_tx(elm327_t *e, uint8_t *buf, size_t cap, uint32_t now) {
    if (!e->started || !buf) return 0;
    if (e->inflight) {
        if (!elapsed(now, e->sent_ms, e->timeout_ms)) return 0;
        complete(e, now, true);
    }
    if (e->polling && elapsed(now, activity_ref(e), SILENT_MS)) begin_reinit(e, now);
    update_link(e, now);
    if ((int32_t)(now - e->not_before_ms) < 0) return 0;

    char tmp[ELM327_CMD_MAX];
    size_t n = 0;
    uint32_t tmo = T_CMD_MS;
    int item = -1;
    uint8_t pid = 0;
    if (e->polling) {
        item = choose_poll(e);
        if (item < 0) return 0;
        if (item == I_ATRV) { memcpy(tmp, "ATRV", 4); n = 4; }
        else { pid = k_item_pid[item]; n = put_pid(tmp, pid, is_can(e->protocol)); }
    } else {
        switch (e->step) {
        case ST_ATZ: case ST_ATE0: case ST_ATL0: case ST_ATS0: case ST_ATH0: case ST_ATAT2: case ST_ATSP0:
            n = strlen(k_at[e->step]);
            memcpy(tmp, k_at[e->step], n);
            if (e->step == ST_ATZ) tmo = T_ATZ_MS;
            break;
        case ST_DETECT: n = put_pid(tmp, 0x00, false); pid = 0x00; tmo = T_DETECT_MS; break;
        case ST_ATDPN: memcpy(tmp, "ATDPN", 5); n = 5; break;
        case ST_BM1: pid = 0x20; n = put_pid(tmp, pid, is_can(e->protocol)); break;
        case ST_BM2: pid = 0x40; n = put_pid(tmp, pid, is_can(e->protocol)); break;
        case ST_ATRV: memcpy(tmp, "ATRV", 4); n = 4; break;
        default: return 0;
        }
    }
    if (cap < n + 1) return 0;  // caller's buffer too small: try again later, no state change
    memcpy(buf, tmp, n);
    buf[n] = '\r';
    memcpy(e->cmd, tmp, n);
    e->cmd_len = (uint8_t)n;
    e->cmd[n] = 0;
    e->cmd_pid = pid;
    e->cmd_item = (int8_t)item;
    e->inflight = true;
    e->sent_ms = now;
    e->timeout_ms = tmo;
    e->resp_len = 0;
    e->txt_len = 0;
    e->txt[0] = 0;
    e->flags = 0;
    e->line_len = 0;  // drop any partial line left over from a previous command
    e->line_ovf = false;
    tmp[n] = 0;
    logline(e, 'T', tmp, now);
    return n + 1;
}
