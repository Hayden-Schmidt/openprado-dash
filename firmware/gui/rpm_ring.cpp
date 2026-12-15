#include "rpm_ring.hpp"

#include "theme.hpp"

namespace {

constexpr int32_t kStartDeg = 135; // lower-left; LVGL angles run clockwise from 3 o'clock
constexpr int32_t kSweepDeg = 270;

struct Ring {
    RpmRingCfg cfg;
    int32_t rpm;
};

lv_color_t zone_color(const Ring *r, int32_t rpm_at) {
    if (rpm_at >= r->cfg.rpm_red) return theme::danger();
    if (rpm_at >= r->cfg.rpm_amber) return theme::amber();
    return theme::accent();
}

int32_t angle_for(const Ring *r, int32_t rpm) {
    return kStartDeg + kSweepDeg * rpm / r->cfg.rpm_max;
}

void draw_cb(lv_event_t *e) {
    lv_obj_t *obj = static_cast<lv_obj_t *>(lv_event_get_target(e));
    lv_layer_t *layer = lv_event_get_layer(e);
    const Ring *r = static_cast<const Ring *>(lv_obj_get_user_data(obj));
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    const int32_t cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2;
    const int32_t n = r->cfg.segments;
    int32_t w = (r->cfg.r_outer - r->cfg.r_inner);
    // Tick width: chord of one segment at the mid radius, minus a gap.
    const int32_t mid = (r->cfg.r_outer + r->cfg.r_inner) / 2;
    int32_t tw = (mid * 314 / 100) * kSweepDeg / 360 / n * 60 / 100; // 60% of the pitch
    if (tw < 2) tw = 2;
    (void)w;

    for (int32_t i = 0; i < n; ++i) {
        const int32_t seg_rpm = (2 * i + 1) * r->cfg.rpm_max / (2 * n); // segment centre rpm
        const int32_t deg = kStartDeg + kSweepDeg * (2 * i + 1) / (2 * n);
        const int32_t c = lv_trigo_cos(deg), s = lv_trigo_sin(deg);
        lv_draw_line_dsc_t d;
        lv_draw_line_dsc_init(&d);
        const bool lit = r->rpm >= 0 && r->rpm >= seg_rpm;
        d.color = lit ? zone_color(r, seg_rpm) : theme::dim();
        d.width = tw;
        d.round_start = 0;
        d.round_end = 0;
        d.p1.x = cx + (r->cfg.r_inner * c >> 15);
        d.p1.y = cy + (r->cfg.r_inner * s >> 15);
        d.p2.x = cx + (r->cfg.r_outer * c >> 15);
        d.p2.y = cy + (r->cfg.r_outer * s >> 15);
        lv_draw_line(layer, &d);
    }
}

void delete_cb(lv_event_t *e) {
    lv_free(lv_obj_get_user_data(static_cast<lv_obj_t *>(lv_event_get_target(e))));
}

} // namespace

lv_obj_t *rpm_ring_create(lv_obj_t *parent, const RpmRingCfg &cfg) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    Ring *r = static_cast<Ring *>(lv_malloc(sizeof(Ring)));
    r->cfg = cfg;
    r->rpm = -1;
    lv_obj_set_user_data(o, r);
    lv_obj_set_size(o, cfg.r_outer * 2 + 2, cfg.r_outer * 2 + 2);
    lv_obj_center(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o, draw_cb, LV_EVENT_DRAW_MAIN, nullptr);
    lv_obj_add_event_cb(o, delete_cb, LV_EVENT_DELETE, nullptr);
    return o;
}

void rpm_ring_set(lv_obj_t *ring, int32_t rpm) {
    Ring *r = static_cast<Ring *>(lv_obj_get_user_data(ring));
    // Re-draw only when a segment boundary is crossed (cuts the redraw rate on a slow core).
    const int32_t step = r->cfg.rpm_max / r->cfg.segments / 2;
    const int32_t q = rpm < 0 ? -1 : rpm / (step > 0 ? step : 1);
    const int32_t cur = r->rpm < 0 ? -1 : r->rpm / (step > 0 ? step : 1);
    r->rpm = rpm;
    if (q != cur) lv_obj_invalidate(ring);
}

void rpm_ring_set_zones(lv_obj_t *ring, int32_t amber, int32_t red) {
    Ring *r = static_cast<Ring *>(lv_obj_get_user_data(ring));
    r->cfg.rpm_amber = amber;
    r->cfg.rpm_red = red;
    lv_obj_invalidate(ring);
}

void rpm_ring_point(lv_obj_t *ring, int32_t rpm, int32_t r_px, int32_t *x, int32_t *y) {
    const Ring *r = static_cast<const Ring *>(lv_obj_get_user_data(ring));
    lv_area_t a;
    lv_obj_get_coords(ring, &a);
    const int32_t deg = angle_for(r, rpm);
    *x = (a.x1 + a.x2) / 2 + (r_px * lv_trigo_cos(deg) >> 15);
    *y = (a.y1 + a.y2) / 2 + (r_px * lv_trigo_sin(deg) >> 15);
}
