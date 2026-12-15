#pragma once
// Integer-only OBD-II mode 01 PID decoding. No FPU on the target, so every formula is
// written with integer arithmetic (truncating division, same as the spec's floor intent).
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Number of data bytes that follow "41 <pid>" for PIDs we understand; 0 if unknown.
size_t pid_data_len(uint8_t pid);

// Decode a PID payload into engineering units (see pid_table.c for units per PID).
// false if the PID is unknown or len is too short.
bool pid_decode(uint8_t pid, const uint8_t *data, size_t len, int32_t *out);

// Locate "41 <pid>" in a decoded response byte stream (robust to CAN headers from ATH1,
// length bytes, multi-frame prefixes). Never relies on fixed offsets. On success *data
// points at the payload inside buf and *avail is the number of bytes present after the
// marker (clipped to the buffer). Returns true if the marker is found even when the
// payload is shorter than pid_data_len(); callers check *avail themselves.
bool pid_find_marker(const uint8_t *buf, size_t len, uint8_t pid, const uint8_t **data, size_t *avail);

// Like pid_find_marker but requires the full payload for known PIDs.
bool pid_find_response(const uint8_t *buf, size_t len, uint8_t pid, const uint8_t **data, size_t *dlen);

// Big-endian 4 byte "supported PIDs" bitmap (MSB = pid base+1).
uint32_t pid_bitmap_from_bytes(const uint8_t *b4);

// ATRV reply ("12.6V", "12.6", "13V") -> millivolts.
bool pid_parse_atrv(const char *s, int32_t *mv);

#ifdef __cplusplus
}
#endif
