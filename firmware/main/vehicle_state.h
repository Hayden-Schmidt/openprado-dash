#pragma once
// GUI's only input. POD, integer-only (ESP32-C3 has no FPU). Unknown values are explicit
// sentinels so the UI never renders a fabricated number.
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VEH_UNKNOWN_U16 0xFFFFu
#define VEH_UNKNOWN_I16 ((int16_t)0x8000)

typedef enum {
    VEH_LINK_IDLE = 0,
    VEH_LINK_SCANNING,
    VEH_LINK_CONNECTING,
    VEH_LINK_INIT,         // AT init / protocol detect / PID scan
    VEH_LINK_RUNNING,
    VEH_LINK_STALE,        // link up but no fresh data (ignition off / ECU asleep)
    VEH_LINK_LOST,         // reconnecting with backoff
} veh_link_t;

typedef struct {
    uint16_t rpm;            // 1 rpm units, VEH_UNKNOWN_U16 if unknown
    uint16_t speed_kph;      // km/h
    int16_t  coolant_c;      // deg C
    int16_t  intake_c;       // deg C
    uint16_t load_pct;       // 0..100
    uint16_t throttle_pct;   // 0..100
    uint16_t map_kpa;
    uint16_t batt_mv;        // adapter (ATRV) or ECU PID 42, millivolts
    uint8_t  link;           // veh_link_t
    char     protocol;       // ELM ATDPN char ('6' = CAN 11/500), 0 if unknown
    uint8_t  pid_count;      // number of Mode 01 PIDs the car reports supported
    uint16_t err_count;      // NO DATA / timeout / parse errors since connect
    bool     stale;          // data older than staleness window -> grey out
    uint32_t sequence;       // increments on every change
} vehicle_state_t;

#ifdef __cplusplus
}
#endif
