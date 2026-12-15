#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../main/obd/pid_table.h"

static int32_t dec(uint8_t pid, uint8_t a, uint8_t b) {
    uint8_t d[2] = {a, b};
    int32_t v = -99999;
    assert(pid_decode(pid, d, pid_data_len(pid), &v));
    return v;
}

int main(void) {
    assert(dec(0x04, 255, 0) == 100 && dec(0x04, 0, 0) == 0 && dec(0x04, 128, 0) == 50);
    assert(dec(0x11, 51, 0) == 20);
    assert(dec(0x05, 0, 0) == -40 && dec(0x05, 130, 0) == 90 && dec(0x0F, 70, 0) == 30);
    assert(dec(0x0B, 101, 0) == 101 && dec(0x0D, 88, 0) == 88);
    assert(dec(0x0C, 0x1A, 0xF8) == 1726);  // (256*26+248)/4
    assert(dec(0x0C, 0, 3) == 0 && dec(0x0C, 255, 255) == 16383);
    assert(dec(0x42, 0x36, 0xB0) == 14000);
    int32_t v;
    uint8_t one[1] = {5};
    assert(!pid_decode(0x0C, one, 1, &v));       // short payload
    assert(!pid_decode(0x77, one, 1, &v));       // unknown PID

    // locating 41 <pid> regardless of framing
    const uint8_t plain[] = {0x41, 0x0C, 0x1A, 0xF8};
    const uint8_t hdr[] = {0x7E8 & 0xFF, 0x04, 0x41, 0x0C, 0x1A, 0xF8};  // headers on
    const uint8_t multi[] = {0x01, 0x14, 0x41, 0x00, 0xBE, 0x3F, 0xA8, 0x13, 0x41, 0x0C, 0x00, 0x04};
    const uint8_t *d; size_t n;
    assert(pid_find_response(plain, sizeof plain, 0x0C, &d, &n) && n == 2 && d[0] == 0x1A);
    assert(pid_find_response(hdr, sizeof hdr, 0x0C, &d, &n) && d[1] == 0xF8);
    assert(pid_find_response(multi, sizeof multi, 0x00, &d, &n) && n == 4);
    assert(pid_bitmap_from_bytes(d) == 0xBE3FA813u);
    assert(!pid_find_response(plain, sizeof plain, 0x0D, &d, &n));
    assert(!pid_find_response(plain, 3, 0x0C, &d, &n));        // truncated
    assert(pid_find_marker(plain, 3, 0x0C, &d, &n) && n == 1);  // marker visible, payload short
    // a data byte equal to 0x41 must not shadow the real marker
    const uint8_t shadow[] = {0x41, 0x0D, 0x41, 0x0C, 0x00, 0x08};
    assert(pid_find_response(shadow, sizeof shadow, 0x0C, &d, &n) && d[1] == 0x08);

    assert(pid_parse_atrv("12.6V", &v) && v == 12600);
    assert(pid_parse_atrv("14.15V", &v) && v == 14150);
    assert(pid_parse_atrv("9.5", &v) && v == 9500);
    assert(pid_parse_atrv("13V", &v) && v == 13000);
    assert(!pid_parse_atrv("", &v) && !pid_parse_atrv("NODATA", &v) && !pid_parse_atrv(".5V", &v));
    puts("pid_test OK");
    return 0;
}
