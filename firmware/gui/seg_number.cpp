#include "seg_number.hpp"

#include "theme.hpp"

namespace {

struct Seg {
    int32_t digits;
    int32_t h;
    int32_t decimals;
    int32_t value;
    lv_color_t color;
};

// Bit n = segment a..g (a top, b top-right, c bottom-right, d bottom, e bottom-left, f top-left, g mid).
const uint8_t kDigitMask[10] = {
    0x3F, // 0 abcdef
    0x06, // 1 bc
    0x5B, // 2 abdeg
    0x4F, // 3 abcdg
    0x66, // 4 bcfg
    0x6D, // 5 acdfg
    0x7D, // 6 acdefg
    0x07, // 7 abc
    0x7F, // 8
    0x6F, // 9 abcdfg
};

int32_t cell_w(const Seg *s) { return s->h * 11 / 20; }   // 0.55 h
int32_t gap_w(const Seg *s) { return s->h / 8; }
int32_t thick(const Seg *s) { return s->h / 9 < 2 ? 2 : s->h / 9; }

int32_t total_w(const Seg *s) {
    int32_t w = s->digits * cell_w(s) + (s->digits - 1) * gap_w(s);
    if (s->decimals > 0) w += thick(s) * 2;
    return w;
}

void seg_line(lv_layer_t *layer, int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t t,
              lv_color_t c) {
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = c;
    d.width = t;
    d.round_start = 1;
    d.round_end = 1;
    d.opa = LV_OPA_COVER;
    d.p1.x = x1;
    d.p1.y = y1;
    d.p2.x = x2;
    d.p2.y = y2;
    lv_draw_line(layer, &d);
}

void draw_cell(lv_layer_t *layer, const Seg *s, int32_t x, int32_t y, uint8_t mask) {
    const int32_t w = cell_w(s);
    const int32_t h = s->h;
    const int32_t t = thick(s);
    const int32_t in = t; // inset so rounded caps do not collide at the corners
    const int32_t x0 = x + t / 2, x1 = x + w - t / 2;
    const int32_t y0 = y + t / 2, ym = y + h / 2, y1 = y + h - t / 2;
    struct { int32_t ax, ay, bx, by; } g[7] = {
        {x0 + in, y0, x1 - in, y0},        // a
        {x1, y0 + in, x1, ym - in / 2},    // b
        {x1, ym + in / 2, x1, y1 - in},    // c
        {x0 + in, y1, x1 - in, y1},        // d
        {x0, ym + in / 2, x0, y1 - in},    // e
        {x0, y0 + in, x0, ym - in / 2},    // f
        {x0 + in, ym, x1 - in, ym},        // g
    };
    for (int i = 0; i < 7; ++i) { // ghost pass
        if (!(mask & (1u << i))) seg_line(layer, g[i].ax, g[i].ay, g[i].bx, g[i].by, t, theme::dim());
    }
    for (int i = 0; i < 7; ++i) { // lit pass on top
        if (mask & (1u << i)) seg_line(layer, g[i].ax, g[i].ay, g[i].bx, g[i].by, t, s->color);
    }
}

void draw_cb(lv_event_t *e) {
    lv_obj_t *obj = static_cast<lv_obj_t *>(lv_event_get_target(e));
    lv_layer_t *layer = lv_event_get_layer(e);
    const Seg *s = static_cast<const Seg *>(lv_obj_get_user_data(obj));
    if (s == nullptr) return;
    lv_area_t a;
    lv_obj_get_coords(obj, &a);

    const int32_t cw = cell_w(s), gw = gap_w(s), t = thick(s);
    int32_t x = a.x1 + (lv_area_get_width(&a) - total_w(s)) / 2;
    const int32_t y = a.y1 + (lv_area_get_height(&a) - s->h) / 2;

    // Decompose value into digits, most significant first; leading zeros stay ghost.
    uint8_t mask[8] = {0};
    int32_t n = s->digits > 8 ? 8 : s->digits;
    if (s->value < 0) {
        for (int32_t i = 0; i < n; ++i) mask[i] = 0x40; // "--"
    } else {
        int32_t v = s->value;
        const int32_t min_digits = s->decimals + 1; // always show 0.x
        for (int32_t i = n - 1; i >= 0; --i) {
            const int32_t d = v % 10;
            v /= 10;
            const int32_t from_right = n - 1 - i;
            mask[i] = (v > 0 || d > 0 || from_right < min_digits) ? kDigitMask[d] : 0;
        }
        if (v > 0) { // overflow: saturate to all 9s rather than show a wrong number
            for (int32_t i = 0; i < n; ++i) mask[i] = kDigitMask[9];
        }
    }
    for (int32_t i = 0; i < n; ++i) {
        draw_cell(layer, s, x, y, mask[i]);
        x += cw + gw;
        if (s->decimals > 0 && i == n - 1 - s->decimals) {
            lv_draw_rect_dsc_t r;
            lv_draw_rect_dsc_init(&r);
            r.bg_color = s->color;
            r.radius = LV_RADIUS_CIRCLE;
            lv_area_t dot;
            dot.x1 = x - gw / 2 - 1;
            dot.y1 = y + s->h - t;
            dot.x2 = dot.x1 + t;
            dot.y2 = dot.y1 + t;
            lv_draw_rect(layer, &r, &dot);
            x += t * 2 - gw / 2;
        }
    }
}

void delete_cb(lv_event_t *e) {
    lv_obj_t *obj = static_cast<lv_obj_t *>(lv_event_get_target(e));
    lv_free(lv_obj_get_user_data(obj));
}

} // namespace

lv_obj_t *seg_number_create(lv_obj_t *parent, int32_t digits, int32_t digit_h, int32_t decimals) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    Seg *s = static_cast<Seg *>(lv_malloc(sizeof(Seg)));
    s->digits = digits;
    s->h = digit_h;
    s->decimals = decimals;
    s->value = -1;
    s->color = theme::fg();
    lv_obj_set_user_data(o, s);
    lv_obj_set_size(o, total_w(s) + 2, digit_h + 2);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o, draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
    lv_obj_add_event_cb(o, delete_cb, LV_EVENT_DELETE, nullptr);
    return o;
}

void seg_number_set(lv_obj_t *obj, int32_t value) {
    Seg *s = static_cast<Seg *>(lv_obj_get_user_data(obj));
    if (s->value == value) return;
    s->value = value;
    lv_obj_invalidate(obj);
}

void seg_number_set_color(lv_obj_t *obj, lv_color_t c) {
    Seg *s = static_cast<Seg *>(lv_obj_get_user_data(obj));
    if (lv_color_eq(s->color, c)) return;
    s->color = c;
    lv_obj_invalidate(obj);
}
