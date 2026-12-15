// App shell: page navigation (swipe), settings (long-press), overlays (link banner, over-temp),
// display pipeline. The GUI never touches BLE/OBD; it only consumes vehicle_state_t.
#include "gui_app.hpp"

#include <cstdio>
#include <cstring>

#include "board_profile.h"
#include "gui_font.hpp"
#include "layout.hpp"
#include "pages.hpp"
#include "pipeline.h"
#include "theme.hpp"

namespace {

constexpr uint32_t kSplashMinMs = 1500;
constexpr uint32_t kNavLockMs = 260;

Screen *s_pages[6];
int s_page_count = 0;
int s_page = 0;
Screen *s_splash = nullptr;
Screen *s_settings = nullptr;
bool s_in_settings = false;
bool s_splash_done = false;
uint32_t s_start_ms = 0;
bool s_started = false;
uint32_t s_nav_lock_until = 0;
uint32_t s_now = 0;

pipeline_t s_pipe;
gui_settings_t s_set = {5800, 105, 100};
void (*s_set_cb)(const gui_settings_t &) = nullptr;

lv_obj_t *s_dim = nullptr;
lv_obj_t *s_banner = nullptr;
lv_obj_t *s_banner_lbl = nullptr;
lv_obj_t *s_hot = nullptr;
lv_obj_t *s_hot_lbl = nullptr;
bool s_hot_shown = false;

class SplashScreen : public Screen {
public:
    SplashScreen() {
        lv_obj_set_style_bg_color(root_, theme::bg(), 0);
        lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
        lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *a = lv_label_create(root_);
        lv_obj_set_style_text_font(a, montserrat_at_most(layout::px(48)), 0);
        lv_obj_set_style_text_color(a, theme::fg(), 0);
        lv_label_set_text(a, "PRADO");
        lv_obj_align(a, LV_ALIGN_CENTER, 0, -layout::px(12));
        lv_obj_t *b = lv_label_create(root_);
        lv_obj_set_style_text_font(b, montserrat_at_most(layout::px(16)), 0);
        lv_obj_set_style_text_color(b, theme::accent(), 0);
        lv_label_set_text(b, "DASH  \xC2\xB7  120 SERIES");
        lv_obj_align(b, LV_ALIGN_CENTER, 0, layout::px(28));
    }
    void update(const display_model_t &) override {}
};

void load(Screen *s, lv_screen_load_anim_t anim) {
    if (anim == LV_SCREEN_LOAD_ANIM_NONE) lv_screen_load(s->root());
    else lv_screen_load_anim(s->root(), anim, 220, 0, false);
}

void goto_page(int idx, lv_screen_load_anim_t anim) {
    if (idx < 0) idx = s_page_count - 1;
    if (idx >= s_page_count) idx = 0;
    s_page = idx;
    s_in_settings = false;
    load(s_pages[s_page], anim);
    s_pages[s_page]->enter();
}

void on_gesture(lv_event_t *) {
    if (s_page_count < 2 || s_in_settings || s_now < s_nav_lock_until) return;
    lv_indev_t *i = lv_indev_active();
    if (i == nullptr) return;
    const lv_dir_t d = lv_indev_get_gesture_dir(i);
    if (d == LV_DIR_LEFT) {
        s_nav_lock_until = s_now + kNavLockMs;
        goto_page(s_page + 1, LV_SCREEN_LOAD_ANIM_MOVE_LEFT);
    } else if (d == LV_DIR_RIGHT) {
        s_nav_lock_until = s_now + kNavLockMs;
        goto_page(s_page - 1, LV_SCREEN_LOAD_ANIM_MOVE_RIGHT);
    }
}

void close_settings() { goto_page(s_page, LV_SCREEN_LOAD_ANIM_NONE); }

void on_long_press(lv_event_t *) {
    if (s_in_settings || s_now < s_nav_lock_until) return;
    s_in_settings = true;
    s_nav_lock_until = s_now + kNavLockMs;
    load(s_settings, LV_SCREEN_LOAD_ANIM_FADE_IN);
}

void apply_cfg_to_pipeline() {
    s_pipe.cfg.rpm_red = static_cast<uint16_t>(s_set.rpm_red);
    s_pipe.cfg.rpm_amber = static_cast<uint16_t>(s_set.rpm_red - 800);
    s_pipe.cfg.coolant_warn_c = static_cast<int16_t>(s_set.coolant_warn_c);
}

const char *banner_text(uint8_t link, bool stale) {
    switch (link) {
    case VEH_LINK_IDLE:
    case VEH_LINK_SCANNING: return "SEARCHING ADAPTER";
    case VEH_LINK_CONNECTING: return "CONNECTING";
    case VEH_LINK_INIT: return "READING ECU";
    case VEH_LINK_STALE: return "NO DATA";
    case VEH_LINK_LOST: return "RECONNECTING";
    default: return stale ? "NO DATA" : nullptr;
    }
}

void create_overlays() {
    lv_obj_t *top = lv_layer_top();
    const bool round =
#if defined(BOARD_SHAPE_ROUND)
        true;
#else
        false;
#endif
    // Stale-data dimmer: a translucent black sheet over the page so an old number is never read
    // as live (screen-level opacity does not propagate to children in LVGL, so dim from above).
    s_dim = lv_obj_create(top);
    lv_obj_remove_style_all(s_dim);
    lv_obj_set_size(s_dim, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_dim, theme::bg(), 0);
    lv_obj_set_style_bg_opa(s_dim, LV_OPA_60, 0);
    if (round) lv_obj_set_style_radius(s_dim, LV_RADIUS_CIRCLE, 0);
    lv_obj_remove_flag(s_dim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_dim, LV_OBJ_FLAG_HIDDEN);

    // Link banner (pill at the top).
    s_banner = lv_obj_create(top);
    lv_obj_remove_style_all(s_banner);
    lv_obj_set_style_bg_color(s_banner, theme::dim(), 0);
    lv_obj_set_style_bg_opa(s_banner, LV_OPA_90, 0);
    lv_obj_set_style_radius(s_banner, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_hor(s_banner, layout::px(12), 0);
    lv_obj_set_style_pad_ver(s_banner, layout::px(4), 0);
    lv_obj_set_size(s_banner, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(s_banner, LV_ALIGN_TOP_MID, 0, round ? layout::px(22) : 8);
    lv_obj_remove_flag(s_banner, LV_OBJ_FLAG_CLICKABLE);
    s_banner_lbl = lv_label_create(s_banner);
    lv_obj_set_style_text_font(s_banner_lbl, montserrat_at_most(round ? layout::px(14) : 14), 0);
    lv_obj_set_style_text_color(s_banner_lbl, theme::amber(), 0);
    lv_label_set_text(s_banner_lbl, "");
    lv_obj_add_flag(s_banner, LV_OBJ_FLAG_HIDDEN);

    // Over-temp: full-panel red wash + text. Outranks page navigation (it sits on the top layer).
    s_hot = lv_obj_create(top);
    lv_obj_remove_style_all(s_hot);
    lv_obj_set_size(s_hot, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_hot, theme::danger(), 0);
    lv_obj_set_style_bg_opa(s_hot, LV_OPA_70, 0);
    if (round) lv_obj_set_style_radius(s_hot, LV_RADIUS_CIRCLE, 0);
    lv_obj_remove_flag(s_hot, LV_OBJ_FLAG_CLICKABLE);
    s_hot_lbl = lv_label_create(s_hot);
    lv_obj_set_style_text_font(s_hot_lbl, montserrat_at_most(round ? layout::px(26) : 24), 0);
    lv_obj_set_style_text_color(s_hot_lbl, theme::fg(), 0);
    lv_obj_set_style_text_align(s_hot_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(s_hot_lbl, "COOLANT\nHOT");
    lv_obj_center(s_hot_lbl);
    lv_obj_add_flag(s_hot, LV_OBJ_FLAG_HIDDEN);
}

void update_overlays(const display_model_t &m) {
    const char *t = banner_text(m.link, m.stale);
    if (t != nullptr) {
        if (std::strcmp(lv_label_get_text(s_banner_lbl), t) != 0) lv_label_set_text(s_banner_lbl, t);
        lv_obj_remove_flag(s_banner, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_banner, LV_OBJ_FLAG_HIDDEN);
    }

    // Blink the wash (~2.5 Hz) so a warning is noticed in peripheral vision.
    if (m.overtemp) {
        char b[32];
        std::snprintf(b, sizeof b, "COOLANT\n%d\xC2\xB0""C", (int)m.coolant_c);
        if (std::strcmp(lv_label_get_text(s_hot_lbl), b) != 0) {
            lv_label_set_text(s_hot_lbl, b);
            lv_obj_center(s_hot_lbl);
        }
        const bool on = ((s_now / 200) & 1) == 0;
        lv_obj_remove_flag(s_hot, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_opa(s_hot, on ? LV_OPA_90 : LV_OPA_50, 0);
        s_hot_shown = true;
    } else if (s_hot_shown) {
        lv_obj_add_flag(s_hot, LV_OBJ_FLAG_HIDDEN);
        s_hot_shown = false;
    }
}

} // namespace

void gui_app_init() {
    pipeline_cfg_t cfg;
    pipeline_default_cfg(&cfg);
    pipeline_init(&s_pipe, &cfg);
    apply_cfg_to_pipeline();

    s_splash = new SplashScreen();
#if defined(BOARD_SHAPE_ROUND)
    s_pages[s_page_count++] = make_home_screen();
    s_pages[s_page_count++] = make_coolant_screen();
    s_pages[s_page_count++] = make_engine_screen();
    s_pages[s_page_count++] = make_trip_screen();
    s_pages[s_page_count++] = make_diag_screen();
    s_settings = make_settings_screen(close_settings);
#else
    s_pages[s_page_count++] = make_rect_screen();
#endif
#if BOARD_HAS_TOUCH
    for (int i = 0; i < s_page_count; ++i) {
        lv_obj_add_event_cb(s_pages[i]->root(), on_gesture, LV_EVENT_GESTURE, nullptr);
        lv_obj_add_event_cb(s_pages[i]->root(), on_long_press, LV_EVENT_LONG_PRESSED, nullptr);
    }
#endif
    create_overlays();
    lv_screen_load(s_splash->root());
}

void gui_app_update(const vehicle_state_t &state, uint32_t now_ms) {
    s_now = now_ms;
    if (!s_started) {
        s_started = true;
        s_start_ms = now_ms;
    }
    display_model_t m;
    pipeline_step(&s_pipe, &state, now_ms, &m);

    if (!s_splash_done && now_ms - s_start_ms >= kSplashMinMs) {
        s_splash_done = true;
        goto_page(s_page, LV_SCREEN_LOAD_ANIM_FADE_IN);
    }
    if (s_splash_done) {
        Screen *active = s_in_settings ? s_settings : s_pages[s_page];
        active->update(m);
        // Stale data is greyed out so an old number is never mistaken for a live one.
        if (m.stale) lv_obj_remove_flag(s_dim, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_dim, LV_OBJ_FLAG_HIDDEN);
    }
    update_overlays(m);
}

gui_settings_t gui_app_settings() { return s_set; }

void gui_app_set_settings(const gui_settings_t &in) {
    gui_settings_t s = in;
    if (s.rpm_red < 3000) s.rpm_red = 3000;
    if (s.rpm_red > 7000) s.rpm_red = 7000;
    if (s.coolant_warn_c < 90) s.coolant_warn_c = 90;
    if (s.coolant_warn_c > 120) s.coolant_warn_c = 120;
    if (s.brightness_pct < 10) s.brightness_pct = 10;
    if (s.brightness_pct > 100) s.brightness_pct = 100;
    s_set = s;
    apply_cfg_to_pipeline();
    if (s_set_cb) s_set_cb(s_set);
}

void gui_app_set_settings_cb(void (*cb)(const gui_settings_t &)) { s_set_cb = cb; }

void gui_app_goto_page(int index) {
    s_splash_done = true;
    goto_page(index, LV_SCREEN_LOAD_ANIM_NONE);
}

int gui_app_page_count() { return s_page_count; }
