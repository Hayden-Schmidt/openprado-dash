#include "transport_fake.h"

#include <string.h>

typedef struct { uint8_t pid, n; } fpid_t;
// PIDs a 1GR-FE advertises (payload length alongside). Ones we do not simulate return zeros.
static const fpid_t k_pids[] = {
    {0x01, 4}, {0x03, 2}, {0x04, 1}, {0x05, 1}, {0x06, 1}, {0x07, 1}, {0x0B, 1}, {0x0C, 2},
    {0x0D, 1}, {0x0E, 1}, {0x0F, 1}, {0x10, 2}, {0x11, 1}, {0x13, 1}, {0x15, 2}, {0x1C, 1},
    {0x1F, 2}, {0x21, 2}, {0x2E, 1}, {0x2F, 1}, {0x31, 2}, {0x33, 1},
    {0x42, 2}, {0x43, 2}, {0x45, 1}, {0x47, 1}, {0x49, 1}, {0x4A, 1},
};
#define NPIDS (sizeof k_pids / sizeof k_pids[0])

typedef struct { unsigned speed, rpm, coolant, intake, load_raw, thr_raw, map, batt_mv; } sim_t;

static void sim_at(const fake_elm_t *f, sim_t *s) {
    uint32_t t = f->time_ms;
    uint32_t ph = (t / 50) % 400, tri = ph < 200 ? ph : 400 - ph;  // triangle 0..200
    s->speed = tri * 120 / 200;
    s->rpm = f->ignition_off ? 0 : 850 + s->speed * 35;
    uint32_t c = 20 + t / 500;
    s->coolant = c > 90 ? 90 : c;
    s->intake = 25 + s->speed / 8;
    s->load_raw = s->speed * 2 + 25;
    s->thr_raw = s->speed * 2;
    s->map = 30 + s->speed / 2;
    s->batt_mv = f->ignition_off ? 12800 : 14100;
}

void fake_elm_truth(const fake_elm_t *f, vehicle_state_t *o) {
    sim_t s;
    sim_at(f, &s);
    memset(o, 0, sizeof *o);
    o->rpm = (uint16_t)s.rpm;
    o->speed_kph = (uint16_t)s.speed;
    o->coolant_c = (int16_t)s.coolant;
    o->intake_c = (int16_t)s.intake;
    o->load_pct = (uint16_t)(s.load_raw * 100 / 255);
    o->throttle_pct = (uint16_t)(s.thr_raw * 100 / 255);
    o->map_kpa = (uint16_t)s.map;
    o->batt_mv = (uint16_t)s.batt_mv;
    o->protocol = (f->quirks & FAKE_Q_KLINE_SLOW) ? '3' : '6';
}

void fake_elm_init(fake_elm_t *f, uint32_t quirks) {
    memset(f, 0, sizeof *f);
    f->quirks = quirks;
    f->echo = f->spaces = f->linefeed = true;  // ELM327 power-on defaults
    f->dead_pid = -1;
}

void fake_elm_set_time(fake_elm_t *f, uint32_t now_ms) { f->time_ms = now_ms; }

// ---- output builder -------------------------------------------------------------------
typedef struct { uint8_t *p; size_t cap, n; } ob_t;
static void put(ob_t *o, const void *d, size_t len) {
    size_t room = o->cap - o->n;
    if (len > room) len = room;
    memcpy(o->p + o->n, d, len);
    o->n += len;
}
static void puts_(ob_t *o, const char *s) { put(o, s, strlen(s)); }
static void line(const fake_elm_t *f, ob_t *o, const char *s) {
    puts_(o, s);
    puts_(o, f->linefeed ? "\r\n" : "\r");
}
static void hexline(const fake_elm_t *f, ob_t *o, const uint8_t *b, size_t n, bool header) {
    static const char hx[] = "0123456789ABCDEF";
    char s[64];
    size_t k = 0;
    if (header) {  // CAN response header 7E8 as ATH1 shows it
        memcpy(s, "7E8", 3); k = 3;
        if (f->spaces) s[k++] = ' ';
    }
    for (size_t i = 0; i < n && k + 3 < sizeof s; i++) {
        s[k++] = hx[b[i] >> 4];
        s[k++] = hx[b[i] & 15];
        if (f->spaces) s[k++] = ' ';  // real ELM327 leaves a trailing space
    }
    s[k] = 0;
    line(f, o, s);
}

static size_t bitmap_bytes(uint8_t base, uint8_t *b4) {
    uint32_t m = 0;
    for (size_t i = 0; i < NPIDS; i++) {
        unsigned p = k_pids[i].pid;
        if (p > base && p <= (unsigned)base + 32u) m |= 1u << (31u - (p - base - 1u));
    }
    // continuation bit: more PIDs in the next range
    for (size_t i = 0; i < NPIDS; i++) if (k_pids[i].pid > base + 32u) { m |= 1u; break; }
    b4[0] = (uint8_t)(m >> 24); b4[1] = (uint8_t)(m >> 16); b4[2] = (uint8_t)(m >> 8); b4[3] = (uint8_t)m;
    return 4;
}

static const fpid_t *find_pid(uint8_t pid) {
    for (size_t i = 0; i < NPIDS; i++) if (k_pids[i].pid == pid) return &k_pids[i];
    return NULL;
}

static void pid_payload(const fake_elm_t *f, uint8_t pid, uint8_t *d, size_t n) {
    sim_t s;
    sim_at(f, &s);
    memset(d, 0, n);
    switch (pid) {
    case 0x04: d[0] = (uint8_t)s.load_raw; break;
    case 0x05: d[0] = (uint8_t)(s.coolant + 40); break;
    case 0x06: case 0x07: d[0] = 0x80; break;
    case 0x0B: d[0] = (uint8_t)s.map; break;
    case 0x0C: d[0] = (uint8_t)((s.rpm * 4) >> 8); d[1] = (uint8_t)(s.rpm * 4); break;
    case 0x0D: d[0] = (uint8_t)s.speed; break;
    case 0x0F: d[0] = (uint8_t)(s.intake + 40); break;
    case 0x11: d[0] = (uint8_t)s.thr_raw; break;
    case 0x42: d[0] = (uint8_t)(s.batt_mv >> 8); d[1] = (uint8_t)s.batt_mv; break;
    default: break;
    }
}

static void do_request(fake_elm_t *f, ob_t *o, uint8_t pid) {
    bool kline = (f->quirks & FAKE_Q_KLINE_SLOW) != 0;
    if (kline) f->latency_ms = 120;
    if (!f->proto_found) {
        bool first = !f->searching_done;
        if ((f->quirks & FAKE_Q_SEARCHING) && first) line(f, o, "SEARCHING...");
        f->searching_done = true;
        if (kline) f->latency_ms = 1800;
        if (f->unable_left || f->ignition_off) {
            if (f->unable_left) f->unable_left--;
            f->searching_done = false;
            line(f, o, "UNABLE TO CONNECT");
            return;
        }
        f->proto_found = true;
    } else if (f->ignition_off) {
        line(f, o, "NO DATA");
        return;
    }
    if (f->nodata_left) { f->nodata_left--; line(f, o, "NO DATA"); return; }
    bool can = !kline;
    uint8_t b[16];
    size_t k = 0, n = 0;
    uint8_t pl[8];
    if (pid == 0x00 || pid == 0x20 || pid == 0x40 || pid == 0x60) {
        n = bitmap_bytes(pid, pl);
        if (pid == 0 && (f->quirks & FAKE_Q_BAD_BITMAP)) n = 1;
    } else {
        const fpid_t *fp = find_pid(pid);
        if (!fp || f->dead_pid == pid) { line(f, o, "NO DATA"); return; }
        n = fp->n;
        pid_payload(f, pid, pl, n);
    }
    if (f->headers) {
        if (can) b[k++] = (uint8_t)(2 + n);
        else { b[k++] = 0x48; b[k++] = 0x6B; b[k++] = 0x11; }
    }
    b[k++] = 0x41;
    b[k++] = pid;
    memcpy(b + k, pl, n);
    k += n;
    hexline(f, o, b, k, f->headers && can);
}

static void do_command(fake_elm_t *f, ob_t *o, const char *raw, size_t rawlen) {
    char c[24];
    size_t n = 0;
    for (size_t i = 0; i < rawlen && n < sizeof c - 1; i++) {
        char ch = raw[i];
        if (ch == ' ') continue;
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        c[n++] = ch;
    }
    c[n] = 0;
    f->commands++;
    f->latency_ms = (f->quirks & FAKE_Q_KLINE_SLOW) ? 40 : 0;
    if (f->mute_left) { f->mute_left--; o->n = 0; return; }
    if (f->quirks & FAKE_Q_GARBAGE) put(o, "\xFF\x00\x7F\x01", 4);
    if (f->echo) { put(o, raw, rawlen); put(o, "\r", 1); }
    if (strcmp(c, "ATZ") == 0) {
        f->echo = f->spaces = f->linefeed = true;
        f->headers = false;
        f->proto_found = false;
        f->searching_done = false;
        line(f, o, "");
        line(f, o, "ELM327 v1.5");
    } else if (strcmp(c, "ATE0") == 0) { f->echo = false; line(f, o, "OK"); }
    else if (strcmp(c, "ATE1") == 0) { f->echo = true; line(f, o, "OK"); }
    else if (strcmp(c, "ATL0") == 0) { f->linefeed = false; line(f, o, "OK"); }
    else if (strcmp(c, "ATL1") == 0) { f->linefeed = true; line(f, o, "OK"); }
    else if (strcmp(c, "ATS0") == 0) { if (!(f->quirks & FAKE_Q_IGNORE_ATS)) f->spaces = false; line(f, o, "OK"); }
    else if (strcmp(c, "ATS1") == 0) { f->spaces = true; line(f, o, "OK"); }
    else if (strcmp(c, "ATH0") == 0) { f->headers = false; line(f, o, "OK"); }
    else if (strcmp(c, "ATH1") == 0) { f->headers = true; line(f, o, "OK"); }
    else if (strcmp(c, "ATAT2") == 0) { line(f, o, (f->quirks & FAKE_Q_ATAT2_UNKNOWN) ? "?" : "OK"); }
    else if (strncmp(c, "ATSP", 4) == 0) { f->proto_found = false; f->searching_done = false; line(f, o, "OK"); }
    else if (strcmp(c, "ATDPN") == 0) {
        line(f, o, !f->proto_found ? "A0" : (f->quirks & FAKE_Q_KLINE_SLOW) ? "A3" : "A6");
    } else if (strcmp(c, "ATRV") == 0) {
        sim_t s;
        sim_at(f, &s);
        char v[8];
        unsigned t = s.batt_mv / 100;  // tenths of a volt
        v[0] = (char)('0' + t / 100 % 10);
        size_t k = t >= 100 ? 1 : 0;
        if (k == 0) v[0] = (char)('0' + t / 10 % 10);
        else v[1] = (char)('0' + t / 10 % 10);
        v[k + 1] = '.';
        v[k + 2] = (char)('0' + t % 10);
        v[k + 3] = 'V';
        v[k + 4] = 0;
        line(f, o, v);
    } else if (n >= 4 && n <= 5 && c[0] == '0' && c[1] == '1') {
        int hi = c[2] <= '9' ? c[2] - '0' : c[2] - 'A' + 10, lo = c[3] <= '9' ? c[3] - '0' : c[3] - 'A' + 10;
        if (hi < 0 || hi > 15 || lo < 0 || lo > 15) line(f, o, "?");
        else do_request(f, o, (uint8_t)(hi * 16 + lo));
    } else line(f, o, "?");
    puts_(o, "\r>");
}

size_t fake_elm_feed_cmd(fake_elm_t *f, const uint8_t *in, size_t len, uint8_t *out, size_t cap) {
    ob_t o = {out, cap, 0};
    for (size_t i = 0; i < len; i++) {
        if (in[i] == '\r') {
            if (f->cmd_len) do_command(f, &o, f->cmd, f->cmd_len);
            f->cmd_len = 0;
        } else if (in[i] != '\n' && f->cmd_len < sizeof f->cmd) {
            f->cmd[f->cmd_len++] = (char)in[i];
        }
    }
    return o.n;
}
