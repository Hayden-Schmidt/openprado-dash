#include "pages.hpp"

#include <cstdio>
#include <cstring>

#include "board_profile.h"
#include "gui_app.hpp"
#include "gui_font.hpp"
#include "layout.hpp"
#include "rpm_ring.hpp"
#include "seg_number.hpp"
#include "theme.hpp"

namespace {

using layout::px;

lv_obj_t *mk_label(lv_obj_t *parent, int32_t font_px, lv_color_t c, const char *text) {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, montserrat_at_most(font_px), 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_label_set_text(l, text);
    return l;
}

void style_root(lv_obj_t *root) {
    lv_obj_set_style_bg_color(root, theme::bg(), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(root, 0, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
}

lv_color_t coolant_color(int32_t c, bool overtemp) {
    if (overtemp || c >= 105) return theme::danger();
    if (c >= 98) return theme::amber();
    if (c < 60) return theme::accent(); // warming up
    return theme::good();
}

// ---------------------------------------------------------------------------------------------
// Home: speed number centre, RPM ring on the rim, coolant chip in the ring's bottom gap.
class HomeScreen : public Screen {
public:
    HomeScreen() {
        style_root(root_);
        const int32_t r = px(119);
        RpmRingCfg cfg{35, r, r - px(13), 7000, 5000, 5800};
        ring_ = rpm_ring_create(root_, cfg);
        for (int k = 1; k <= 7; ++k) { // 1..7 (x1000 rpm) labels just inside the ring
            char t[2] = {static_cast<char>('0' + k), 0};
            lv_obj_t *l = mk_label(root_, px(14), k >= 6 ? theme::danger() : theme::muted(), t);
            int32_t x, y;
            rpm_ring_point(ring_, k * 1000, r - px(26), &x, &y);
            lv_obj_update_layout(l);
            lv_obj_set_pos(l, x - lv_obj_get_width(l) / 2, y - lv_obj_get_height(l) / 2);
        }
        speed_ = seg_number_create(root_, 3, px(78));
        lv_obj_align(speed_, LV_ALIGN_CENTER, 0, -px(10));
        kmh_ = mk_label(root_, px(16), theme::muted(), "km/h");
        lv_obj_align(kmh_, LV_ALIGN_CENTER, 0, px(44));
        coolant_ = mk_label(root_, px(20), theme::good(), "--");
        lv_obj_align(coolant_, LV_ALIGN_CENTER, 0, px(88));
    }
    void update(const display_model_t &m) override {
        if (m.rpm_red != red_ || m.rpm_amber != amber_) {
            red_ = m.rpm_red; amber_ = m.rpm_amber;
            rpm_ring_set_zones(ring_, amber_, red_);
        }
        rpm_ring_set(ring_, m.rpm_valid ? m.rpm : -1);
        seg_number_set(speed_, m.speed_valid ? m.speed_kph : -1);
        char b[16];
        if (m.coolant_valid) std::snprintf(b, sizeof b, "%d\xC2\xB0""C", (int)m.coolant_c);
        else std::snprintf(b, sizeof b, "--");
        if (std::strcmp(lv_label_get_text(coolant_), b) != 0) lv_label_set_text(coolant_, b);
        lv_obj_set_style_text_color(coolant_, m.coolant_valid ? coolant_color(m.coolant_c, m.overtemp)
                                                               : theme::muted(), 0);
        lv_obj_align(coolant_, LV_ALIGN_CENTER, 0, px(88));
    }
private:
    lv_obj_t *ring_, *speed_, *kmh_, *coolant_;
    int32_t red_ = 5800, amber_ = 5000;
};

// ---------------------------------------------------------------------------------------------
class CoolantScreen : public Screen {
public:
    CoolantScreen() {
        style_root(root_);
        arc_ = lv_arc_create(root_);
        lv_obj_set_size(arc_, px(228), px(228));
        lv_obj_center(arc_);
        lv_arc_set_rotation(arc_, 135);
        lv_arc_set_bg_angles(arc_, 0, 270);
        lv_arc_set_range(arc_, 40, 120);
        lv_arc_set_value(arc_, 40);
        lv_obj_remove_flag(arc_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_arc_width(arc_, px(16), LV_PART_MAIN);
        lv_obj_set_style_arc_width(arc_, px(16), LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(arc_, theme::dim(), LV_PART_MAIN);
        lv_obj_set_style_opa(arc_, LV_OPA_TRANSP, LV_PART_KNOB);
        title_ = mk_label(root_, px(16), theme::muted(), "COOLANT");
        lv_obj_align(title_, LV_ALIGN_CENTER, 0, -px(62));
        num_ = seg_number_create(root_, 3, px(64));
        lv_obj_align(num_, LV_ALIGN_CENTER, 0, 0);
        unit_ = mk_label(root_, px(20), theme::muted(), "\xC2\xB0""C");
        lv_obj_align(unit_, LV_ALIGN_CENTER, 0, px(50));
        scale_ = mk_label(root_, px(12), theme::muted(), "40            120");
        lv_obj_align(scale_, LV_ALIGN_CENTER, 0, px(104));
    }
    void update(const display_model_t &m) override {
        const lv_color_t c = m.coolant_valid ? coolant_color(m.coolant_c, m.overtemp) : theme::muted();
        lv_arc_set_value(arc_, m.coolant_valid ? m.coolant_c : 40);
        lv_obj_set_style_arc_color(arc_, c, LV_PART_INDICATOR);
        seg_number_set(num_, m.coolant_valid && m.coolant_c >= 0 ? m.coolant_c : -1);
        seg_number_set_color(num_, c);
    }
private:
    lv_obj_t *arc_, *title_, *num_, *unit_, *scale_;
};

// ---------------------------------------------------------------------------------------------
class EngineScreen : public Screen {
public:
    EngineScreen() {
        style_root(root_);
        static const char *names[4] = {"LOAD", "THROTTLE", "INTAKE", "MAP"};
        const int32_t row_h = px(38), top = px(240) / 2 - 2 * row_h - px(2);
        row_h_ = row_h; top_ = top;
        const int32_t w = px(150);
        for (int i = 0; i < 4; ++i) {
            lv_obj_t *n = mk_label(root_, px(14), theme::muted(), names[i]);
            lv_obj_align(n, LV_ALIGN_TOP_LEFT, px(45), top + i * row_h);
            val_[i] = mk_label(root_, px(16), theme::fg(), "--");
            lv_obj_align(val_[i], LV_ALIGN_TOP_RIGHT, -px(45), top + i * row_h);
            bar_[i] = lv_bar_create(root_);
            lv_obj_set_size(bar_[i], w, px(8));
            lv_obj_align(bar_[i], LV_ALIGN_TOP_MID, 0, top + i * row_h + px(20));
            lv_bar_set_range(bar_[i], 0, 100);
            lv_obj_set_style_bg_color(bar_[i], theme::dim(), LV_PART_MAIN);
            lv_obj_set_style_bg_color(bar_[i], theme::accent(), LV_PART_INDICATOR);
        }
    }
    void update(const display_model_t &m) override {
        set(0, m.load_valid, m.load_pct, m.load_pct, "%");
        set(1, m.throttle_valid, m.throttle_pct, m.throttle_pct, "%");
        set(2, m.intake_valid, m.intake_c, (m.intake_c + 20) * 100 / 100, "\xC2\xB0""C"); // -20..80
        set(3, m.map_valid, m.map_kpa, m.map_kpa * 100 / 255, " kPa");
    }
private:
    void set(int i, bool valid, int32_t v, int32_t bar, const char *unit) {
        char b[20];
        if (valid) std::snprintf(b, sizeof b, "%d%s", (int)v, unit);
        else std::snprintf(b, sizeof b, "--");
        if (std::strcmp(lv_label_get_text(val_[i]), b) != 0) lv_label_set_text(val_[i], b);
        lv_obj_align(val_[i], LV_ALIGN_TOP_RIGHT, -px(45), top_ + i * row_h_);
        if (bar < 0) bar = 0;
        if (bar > 100) bar = 100;
        lv_bar_set_value(bar_[i], valid ? bar : 0, LV_ANIM_OFF);
    }
    lv_obj_t *val_[4], *bar_[4];
    int32_t row_h_ = 0, top_ = 0;
};

// ---------------------------------------------------------------------------------------------
class TripScreen : public Screen {
public:
    TripScreen() {
        style_root(root_);
        t1_ = mk_label(root_, px(16), theme::muted(), "BATTERY");
        lv_obj_align(t1_, LV_ALIGN_CENTER, 0, -px(78));
        volts_ = seg_number_create(root_, 3, px(58), 1);
        lv_obj_align(volts_, LV_ALIGN_CENTER, -px(6), -px(34));
        v_unit_ = mk_label(root_, px(20), theme::muted(), "V");
        lv_obj_align(v_unit_, LV_ALIGN_CENTER, px(66), -px(10));
        t2_ = mk_label(root_, px(16), theme::muted(), "TRIP");
        lv_obj_align(t2_, LV_ALIGN_CENTER, 0, px(30));
        trip_ = mk_label(root_, px(38), theme::fg(), "0.0 km");
        lv_obj_align(trip_, LV_ALIGN_CENTER, 0, px(66));
    }
    void update(const display_model_t &m) override {
        seg_number_set(volts_, m.batt_valid ? (m.batt_mv + 50) / 100 : -1);
        seg_number_set_color(volts_, m.batt_low ? theme::danger() : theme::fg());
        char b[24];
        std::snprintf(b, sizeof b, "%d.%d km", (int)(m.trip_m / 1000), (int)((m.trip_m % 1000) / 100));
        if (std::strcmp(lv_label_get_text(trip_), b) != 0) {
            lv_label_set_text(trip_, b);
            lv_obj_align(trip_, LV_ALIGN_CENTER, 0, px(66));
        }
    }
private:
    lv_obj_t *t1_, *volts_, *v_unit_, *t2_, *trip_;
};

// ---------------------------------------------------------------------------------------------
const char *link_name(uint8_t l) {
    switch (l) {
    case VEH_LINK_IDLE: return "IDLE";
    case VEH_LINK_SCANNING: return "SCANNING";
    case VEH_LINK_CONNECTING: return "CONNECTING";
    case VEH_LINK_INIT: return "INIT";
    case VEH_LINK_RUNNING: return "RUNNING";
    case VEH_LINK_STALE: return "NO DATA";
    case VEH_LINK_LOST: return "RECONNECT";
    default: return "?";
    }
}

const char *proto_name(char p) {
    switch (p) {
    case '3': return "ISO 9141-2";
    case '4': return "KWP 5-baud";
    case '5': return "KWP fast";
    case '6': return "CAN 11/500";
    case '7': return "CAN 29/500";
    case '8': return "CAN 11/250";
    case '9': return "CAN 29/250";
    default: return "--";
    }
}

class DiagScreen : public Screen {
public:
    DiagScreen() {
        style_root(root_);
        title_ = mk_label(root_, px(16), theme::muted(), "DIAGNOSTICS");
        lv_obj_align(title_, LV_ALIGN_CENTER, 0, -px(80));
        for (int i = 0; i < 4; ++i) {
            k_[i] = mk_label(root_, px(14), theme::muted(), "");
            v_[i] = mk_label(root_, px(18), theme::fg(), "");
        }
        lv_label_set_text(k_[0], "LINK");
        lv_label_set_text(k_[1], "PROTO");
        lv_label_set_text(k_[2], "PIDS");
        lv_label_set_text(k_[3], "ERRORS");
        for (int i = 0; i < 4; ++i) {
            lv_obj_align(k_[i], LV_ALIGN_TOP_LEFT, px(34), px(78) + i * px(30));
        }
    }
    void update(const display_model_t &m) override {
        char b[24];
        set(0, link_name(m.link));
        set(1, proto_name(m.protocol));
        std::snprintf(b, sizeof b, "%d", (int)m.pid_count);
        set(2, b);
        std::snprintf(b, sizeof b, "%d", (int)m.err_count);
        set(3, b);
    }
private:
    void set(int i, const char *s) {
        if (std::strcmp(lv_label_get_text(v_[i]), s) == 0) return;
        lv_label_set_text(v_[i], s);
        lv_obj_align(v_[i], LV_ALIGN_TOP_LEFT, px(112), px(75) + i * px(30));
    }
    lv_obj_t *title_, *k_[4], *v_[4];
};

// ---------------------------------------------------------------------------------------------
// Rect 172x320, no touch: one glanceable page.
class RectScreen : public Screen {
public:
    RectScreen() {
        style_root(root_);
        speed_ = seg_number_create(root_, 3, 84);
        lv_obj_align(speed_, LV_ALIGN_TOP_MID, 0, 18);
        kmh_ = mk_label(root_, 14, theme::muted(), "km/h");
        lv_obj_align(kmh_, LV_ALIGN_TOP_MID, 0, 112);
        rpm_lbl_ = mk_label(root_, 20, theme::fg(), "-- rpm");
        lv_obj_align(rpm_lbl_, LV_ALIGN_TOP_LEFT, 12, 138);
        rpm_bar_ = lv_bar_create(root_);
        lv_obj_set_size(rpm_bar_, 148, 12);
        lv_obj_align(rpm_bar_, LV_ALIGN_TOP_MID, 0, 166);
        lv_bar_set_range(rpm_bar_, 0, 7000);
        lv_obj_set_style_bg_color(rpm_bar_, theme::dim(), LV_PART_MAIN);
        lv_obj_set_style_bg_color(rpm_bar_, theme::accent(), LV_PART_INDICATOR);
        static const char *names[5] = {"COOLANT", "BATTERY", "LOAD", "THROTTLE", "INTAKE"};
        for (int i = 0; i < 5; ++i) {
            lv_obj_t *n = mk_label(root_, 14, theme::muted(), names[i]);
            lv_obj_align(n, LV_ALIGN_TOP_LEFT, 12, 192 + i * 25);
            v_[i] = mk_label(root_, 18, theme::fg(), "--");
            lv_obj_align(v_[i], LV_ALIGN_TOP_RIGHT, -12, 190 + i * 25);
        }
    }
    void update(const display_model_t &m) override {
        seg_number_set(speed_, m.speed_valid ? m.speed_kph : -1);
        char b[24];
        if (m.rpm_valid) std::snprintf(b, sizeof b, "%d rpm", (int)m.rpm); else std::snprintf(b, sizeof b, "-- rpm");
        if (std::strcmp(lv_label_get_text(rpm_lbl_), b) != 0) lv_label_set_text(rpm_lbl_, b);
        lv_bar_set_value(rpm_bar_, m.rpm_valid ? m.rpm : 0, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(rpm_bar_, m.rpm >= m.rpm_red ? theme::danger() : m.rpm >= m.rpm_amber ? theme::amber() : theme::accent(),
                                  LV_PART_INDICATOR);
        fmt(0, m.coolant_valid, "%d\xC2\xB0""C", m.coolant_c, m.coolant_valid ? coolant_color(m.coolant_c, m.overtemp) : theme::muted());
        char vb[16];
        if (m.batt_valid) std::snprintf(vb, sizeof vb, "%d.%dV", (int)(m.batt_mv / 1000), (int)((m.batt_mv % 1000) / 100));
        else std::snprintf(vb, sizeof vb, "--");
        txt(1, vb, m.batt_low ? theme::danger() : theme::fg());
        fmt(2, m.load_valid, "%d%%", m.load_pct, theme::fg());
        fmt(3, m.throttle_valid, "%d%%", m.throttle_pct, theme::fg());
        fmt(4, m.intake_valid, "%d\xC2\xB0""C", m.intake_c, theme::fg());
    }
private:
    void fmt(int i, bool valid, const char *f, int32_t v, lv_color_t c) {
        char b[16];
        if (valid) std::snprintf(b, sizeof b, f, (int)v); else std::snprintf(b, sizeof b, "--");
        txt(i, b, valid ? c : theme::muted());
    }
    void txt(int i, const char *s, lv_color_t c) {
        if (std::strcmp(lv_label_get_text(v_[i]), s) != 0) {
            lv_label_set_text(v_[i], s);
            lv_obj_align(v_[i], LV_ALIGN_TOP_RIGHT, -12, 190 + i * 25);
        }
        lv_obj_set_style_text_color(v_[i], c, 0);
    }
    lv_obj_t *speed_, *kmh_, *rpm_lbl_, *rpm_bar_, *v_[5];
};

// ---------------------------------------------------------------------------------------------
// Settings (round, touch): redline, coolant warning, brightness. +/- buttons: sturdy on a tiny
// touch target and no keyboard needed.
void (*s_back)() = nullptr;

class SettingsScreen : public Screen {
public:
    SettingsScreen() {
        style_root(root_);
        title_ = mk_label(root_, px(16), theme::muted(), "SETTINGS");
        lv_obj_align(title_, LV_ALIGN_CENTER, 0, -px(86));
        row(0, "REDLINE", -px(52));
        row(1, "COOL WARN", -px(8));
        row(2, "BRIGHT", px(36));
        back_ = lv_button_create(root_);
        lv_obj_set_size(back_, px(90), px(32));
        lv_obj_align(back_, LV_ALIGN_CENTER, 0, px(84));
        lv_obj_set_style_bg_color(back_, theme::accent(), 0);
        lv_obj_t *bl = mk_label(back_, px(16), theme::bg(), "BACK");
        lv_obj_center(bl);
        lv_obj_add_event_cb(back_, [](lv_event_t *) { if (s_back) s_back(); }, LV_EVENT_CLICKED, nullptr);
        refresh();
    }
    void update(const display_model_t &) override { refresh(); }
private:
    void row(int i, const char *name, int32_t y) {
        lv_obj_t *n = mk_label(root_, px(12), theme::muted(), name);
        lv_obj_align(n, LV_ALIGN_CENTER, 0, y - px(14));
        for (int s = 0; s < 2; ++s) {
            lv_obj_t *b = lv_button_create(root_);
            lv_obj_set_size(b, px(40), px(30));
            lv_obj_align(b, LV_ALIGN_CENTER, s == 0 ? -px(70) : px(70), y + px(6));
            lv_obj_set_style_bg_color(b, theme::dim(), 0);
            lv_obj_t *l = mk_label(b, px(20), theme::fg(), s == 0 ? "-" : "+");
            lv_obj_center(l);
            lv_obj_set_user_data(b, reinterpret_cast<void *>(static_cast<intptr_t>(i * 2 + s)));
            lv_obj_add_event_cb(b, [](lv_event_t *e) {
                const intptr_t id = reinterpret_cast<intptr_t>(lv_obj_get_user_data(static_cast<lv_obj_t *>(lv_event_get_target(e))));
                gui_settings_t s = gui_app_settings();
                const int d = (id & 1) ? 1 : -1;
                switch (id >> 1) {
                case 0: s.rpm_red += d * 100; break;
                case 1: s.coolant_warn_c += d; break;
                default: s.brightness_pct += d * 10; break;
                }
                gui_app_set_settings(s);
            }, LV_EVENT_CLICKED, nullptr);
        }
        val_[i] = mk_label(root_, px(18), theme::fg(), "");
        lv_obj_align(val_[i], LV_ALIGN_CENTER, 0, y + px(6));
    }
    void refresh() {
        const gui_settings_t s = gui_app_settings();
        char b[16];
        std::snprintf(b, sizeof b, "%d", (int)s.rpm_red); put(0, b, -px(52));
        std::snprintf(b, sizeof b, "%d\xC2\xB0""C", (int)s.coolant_warn_c); put(1, b, -px(8));
        std::snprintf(b, sizeof b, "%d%%", (int)s.brightness_pct); put(2, b, px(36));
    }
    void put(int i, const char *s, int32_t y) {
        if (std::strcmp(lv_label_get_text(val_[i]), s) == 0) return;
        lv_label_set_text(val_[i], s);
        lv_obj_align(val_[i], LV_ALIGN_CENTER, 0, y + px(6));
    }
    lv_obj_t *title_, *back_, *val_[3];
};

} // namespace

Screen *make_home_screen() { return new HomeScreen(); }
Screen *make_coolant_screen() { return new CoolantScreen(); }
Screen *make_engine_screen() { return new EngineScreen(); }
Screen *make_trip_screen() { return new TripScreen(); }
Screen *make_diag_screen() { return new DiagScreen(); }
Screen *make_rect_screen() { return new RectScreen(); }
Screen *make_settings_screen(void (*on_back)()) {
    s_back = on_back;
    return new SettingsScreen();
}
