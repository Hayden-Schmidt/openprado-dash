#pragma once
// NimBLE central for BLE ELM327 adapters. Finds the adapter (saved address, name hints, or the
// FFF0/FFE0/18F0 service in the advert), connects, discovers GATT, picks a notify + write
// characteristic (works for FFF1/FFF2, FFE1, 2AF0/2AF1 and Nordic UART), subscribes, and exposes a
// byte pipe. The OBD core never sees any of this: it only reads/writes bytes.
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BLE_CEN_IDLE = 0,    // waiting to (re)scan (backoff)
    BLE_CEN_SCANNING,
    BLE_CEN_CONNECTING,
    BLE_CEN_DISCOVERING, // GATT discovery + subscribe
    BLE_CEN_READY,       // byte pipe usable
} ble_cen_state_t;

void ble_central_init(void);
ble_cen_state_t ble_central_state(void);
// Increments every time the pipe becomes READY (new connection): the OBD task restarts the
// ELM327 init when it changes.
uint32_t ble_central_generation(void);
int ble_central_write(const uint8_t *data, size_t len); // 0 on success
size_t ble_central_read(uint8_t *buf, size_t cap);      // non-blocking; bytes copied

#ifdef __cplusplus
}
#endif
