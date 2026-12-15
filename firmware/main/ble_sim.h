#pragma once
// "elm_sim" desk rig: this board pretends to be a BLE ELM327 (service FFF0, notify FFF1, write
// FFF2) backed by the same scripted fake used by the host tests, so a second board running the
// real dash firmware can be tested end to end on the bench without a car.
#ifdef __cplusplus
extern "C" {
#endif
void ble_sim_start(void);
#ifdef __cplusplus
}
#endif
