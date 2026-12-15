#pragma once
// Colour/design tokens. One place so every page agrees; semantic colours (warn/danger) are
// separate from the accent so a theme change never recolours a warning.
#include "lvgl.h"

namespace theme {
inline lv_color_t bg() { return lv_color_hex(0x000000); }
inline lv_color_t fg() { return lv_color_hex(0xFFFFFF); }
inline lv_color_t accent() { return lv_color_hex(0x00C8FF); }
inline lv_color_t amber() { return lv_color_hex(0xFFB300); }
inline lv_color_t danger() { return lv_color_hex(0xFF3B30); }
inline lv_color_t good() { return lv_color_hex(0x2EE6A6); }
inline lv_color_t dim() { return lv_color_hex(0x16202A); }
inline lv_color_t muted() { return lv_color_hex(0x7A8794); }
} // namespace theme
