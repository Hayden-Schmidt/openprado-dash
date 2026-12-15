#include "pid_table.h"

static const struct { uint8_t pid; uint8_t n; } k_len[] = {
    {0x00, 4}, {0x04, 1}, {0x05, 1}, {0x0B, 1}, {0x0C, 2}, {0x0D, 1},
    {0x0F, 1}, {0x11, 1}, {0x20, 4}, {0x40, 4}, {0x42, 2}, {0x60, 4},
};

size_t pid_data_len(uint8_t pid) {
    for (size_t i = 0; i < sizeof k_len / sizeof k_len[0]; i++)
        if (k_len[i].pid == pid) return k_len[i].n;
    return 0;
}

// Units: 04/11 percent, 05/0F deg C, 0B kPa, 0C rpm, 0D km/h, 42 millivolts.
bool pid_decode(uint8_t pid, const uint8_t *d, size_t len, int32_t *out) {
    size_t n = pid_data_len(pid);
    if (n == 0 || len < n || !d || !out) return false;
    int32_t a = d[0];
    int32_t b = n > 1 ? d[1] : 0;
    switch (pid) {
    case 0x04: case 0x11: *out = a * 100 / 255; return true;
    case 0x05: case 0x0F: *out = a - 40; return true;
    case 0x0B: case 0x0D: *out = a; return true;
    case 0x0C: *out = (256 * a + b) / 4; return true;
    case 0x42: *out = 256 * a + b; return true;
    default: return false;  // bitmaps are handled via pid_bitmap_from_bytes
    }
}

bool pid_find_marker(const uint8_t *buf, size_t len, uint8_t pid, const uint8_t **data, size_t *avail) {
    if (!buf || len < 2) return false;
    for (size_t i = 0; i + 1 < len; i++) {
        if (buf[i] == 0x41 && buf[i + 1] == pid) {
            if (data) *data = buf + i + 2;
            if (avail) *avail = len - (i + 2);
            return true;
        }
    }
    return false;
}

bool pid_find_response(const uint8_t *buf, size_t len, uint8_t pid, const uint8_t **data, size_t *dlen) {
    size_t need = pid_data_len(pid);
    if (need == 0 || !buf) return false;
    // Scan every candidate: a false marker (e.g. data byte 0x41) must not hide a real one.
    for (size_t i = 0; i + 1 < len; i++) {
        if (buf[i] == 0x41 && buf[i + 1] == pid && len - (i + 2) >= need) {
            if (data) *data = buf + i + 2;
            if (dlen) *dlen = need;
            return true;
        }
    }
    return false;
}

uint32_t pid_bitmap_from_bytes(const uint8_t *b) {
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
}

bool pid_parse_atrv(const char *s, int32_t *mv) {
    if (!s || !mv) return false;
    while (*s == ' ') s++;
    int32_t whole = 0, frac = 0, scale = 100;
    int nd = 0;
    while (*s >= '0' && *s <= '9') {
        whole = whole * 10 + (*s++ - '0');
        if (++nd > 3) return false;
    }
    if (nd == 0) return false;
    if (*s == '.') {
        s++;
        while (*s >= '0' && *s <= '9') {
            if (scale > 0) { frac += (*s - '0') * (scale * 10 / 10); scale /= 10; }
            s++;
        }
    }
    // frac accumulated as hundreds-of-mV steps: first decimal = 100 mV, second = 10 mV...
    *mv = whole * 1000 + frac;
    return true;
}
