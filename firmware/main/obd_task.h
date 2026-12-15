#pragma once
// Glue between the BLE byte pipe, the sans-IO ELM327 core and the GUI. obd_task is the ONLY writer
// of the shared vehicle_state; every reader takes a copy through obd_state_snapshot().
#include "vehicle_state.h"

#ifdef __cplusplus
extern "C" {
#endif
void obd_task_start(void);
void obd_state_init(void);
void obd_state_publish(const vehicle_state_t *s);   // single writer (obd_task, or elm_sim task)
void obd_state_snapshot(vehicle_state_t *out);
#ifdef __cplusplus
}
#endif
