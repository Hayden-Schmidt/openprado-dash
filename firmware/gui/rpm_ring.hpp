#pragma once
// Segmented tachometer ring drawn round the panel rim (270 degree sweep, gap at the bottom).
// Integer trig (lv_trigo_*) only. Zone colours: accent < amber < red.
#include "lvgl.h"

struct RpmRingCfg {
    int32_t segments;   // tick count
    int32_t r_outer;    // px
    int32_t r_inner;    // px
    int32_t rpm_max;
    int32_t rpm_amber;
    int32_t rpm_red;
};

lv_obj_t *rpm_ring_create(lv_obj_t *parent, const RpmRingCfg &cfg);
void rpm_ring_set(lv_obj_t *ring, int32_t rpm /* <0 = unknown */);
void rpm_ring_set_zones(lv_obj_t *ring, int32_t amber, int32_t red);
// Screen position of the rpm value on a circle of radius r around the ring centre (for labels).
void rpm_ring_point(lv_obj_t *ring, int32_t rpm, int32_t r, int32_t *x, int32_t *y);
