#pragma once
// Procedural seven-segment number widget. Crisp at any size, integer-only, no big font in flash
// (LVGL's bundled Montserrat tops out at 48 px, too small for a speedo). Unlit segments are drawn
// as a dim "ghost" so the number does not jump around as digits change.
#include "lvgl.h"

// Creates a widget `digits` cells wide, each cell `digit_h` px tall. `decimals` > 0 draws a decimal
// point before the last `decimals` digits (value is then the scaled integer, e.g. 126 -> "12.6").
lv_obj_t *seg_number_create(lv_obj_t *parent, int32_t digits, int32_t digit_h, int32_t decimals = 0);
// value < 0 renders "--" (unknown). Only invalidates when something changed.
void seg_number_set(lv_obj_t *obj, int32_t value);
void seg_number_set_color(lv_obj_t *obj, lv_color_t c);
