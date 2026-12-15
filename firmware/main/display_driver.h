#pragma once
#ifdef __cplusplus
extern "C" {
#endif
// Owns the panel, backlight and the one lv_display_t the GUI draws into (the GUI only uses the
// generic LVGL display API). Call order: display_driver_hold_dark() first thing in app_main,
// then lv_init(), display_driver_init(), (draw first frame), display_driver_backlight_on().
void display_driver_hold_dark(void);
void display_driver_init(void);
void display_driver_backlight_on(void);
// 10..100 percent; works only after backlight_on().
void display_driver_set_brightness(int pct);
#ifdef __cplusplus
}
#endif
