#pragma once
// Byte-pipe the OBD task uses to talk to the adapter (BLE GATT write, UART, or the fake
// ELM in tests). Deliberately tiny: the elm327 core is sans-IO.
//
//  TX: the owner calls elm327_next_tx() and hands the bytes to transport.write().
//  RX: there is no read hook. Whatever the transport receives (BLE notify chunks of any
//      size, split anywhere) is pushed into elm327_feed() together with a now_ms stamp.
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    // Returns number of bytes accepted (== len on success) or <0 on error.
    int (*write)(void *ctx, const uint8_t *data, size_t len);
    void *ctx;
} obd_transport_t;

#ifdef __cplusplus
}
#endif
