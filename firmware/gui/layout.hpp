#pragma once
// Geometry helpers. Round layouts are authored on a 240 px reference frame and scaled to the real
// panel (so a 466 px AMOLED reuses them); rect layouts are authored natively for the 172x320 panel.
#include "board_profile.h"
#include "lvgl.h"

namespace layout {
inline int32_t width() { return lv_display_get_horizontal_resolution(lv_display_get_default()); }
inline int32_t height() { return lv_display_get_vertical_resolution(lv_display_get_default()); }
// Scale a 240-reference pixel value to the live panel (round layouts).
inline int32_t px(int32_t ref240) {
    const int32_t d = width() < height() ? width() : height();
    return (ref240 * d + 120) / 240;
}
} // namespace layout
