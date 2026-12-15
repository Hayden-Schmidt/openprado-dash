#include <assert.h>
#include <stdio.h>

#include "pipeline.h"

static vehicle_state_t unknown(void) {
    vehicle_state_t s = {0};
    s.rpm = VEH_UNKNOWN_U16; s.speed_kph = VEH_UNKNOWN_U16; s.coolant_c = VEH_UNKNOWN_I16;
    s.intake_c = VEH_UNKNOWN_I16; s.load_pct = VEH_UNKNOWN_U16; s.throttle_pct = VEH_UNKNOWN_U16;
    s.map_kpa = VEH_UNKNOWN_U16; s.batt_mv = VEH_UNKNOWN_U16;
    s.link = VEH_LINK_RUNNING;
    return s;
}

int main(void) {
    pipeline_cfg_t cfg; pipeline_default_cfg(&cfg);
    pipeline_t p; pipeline_init(&p, &cfg);
    display_model_t m;
    vehicle_state_t s = unknown();

    pipeline_step(&p, &s, 0, &m);
    assert(!m.rpm_valid && !m.speed_valid && !m.coolant_valid && !m.overtemp);

    s.rpm = 800;
    pipeline_step(&p, &s, 16, &m);
    assert(m.rpm_valid && m.rpm == 800);
    s.rpm = 3000;
    int32_t prev = m.rpm;
    for (uint32_t t = 32; t < 1000; t += 16) {
        pipeline_step(&p, &s, t, &m);
        assert(m.rpm >= prev && m.rpm <= 3000);
        prev = m.rpm;
    }
    assert(m.rpm > 2990);

    s.coolant_c = 106; pipeline_step(&p, &s, 1100, &m); assert(m.overtemp);
    s.coolant_c = 102; pipeline_step(&p, &s, 1116, &m); assert(m.overtemp);
    s.coolant_c = 99;  pipeline_step(&p, &s, 1132, &m); assert(!m.overtemp);
    s.link = VEH_LINK_STALE; s.stale = true; s.coolant_c = 120;
    pipeline_step(&p, &s, 1148, &m); assert(!m.overtemp && m.stale);

    pipeline_init(&p, &cfg);
    s = unknown(); s.speed_kph = 36;
    for (uint32_t t = 0; t <= 10000; t += 100) pipeline_step(&p, &s, t, &m);
    assert(m.trip_m >= 99 && m.trip_m <= 100);
    pipeline_step(&p, &s, 200000, &m);
    assert(m.trip_m <= 110);

    printf("pipeline_test ok\n");
    return 0;
}
