#include "fixture.hpp"

#include <cstring>

bool parse_scenario(const char *n, Scenario *out) {
    static const struct { const char *name; Scenario s; } t[] = {
        {"drive", Scenario::Drive}, {"overtemp", Scenario::Overtemp}, {"lost", Scenario::Lost},
        {"unknown", Scenario::Unknown}, {"idle", Scenario::Idle}};
    for (const auto &e : t) {
        if (std::strcmp(n, e.name) == 0) { *out = e.s; return true; }
    }
    return false;
}

namespace {
vehicle_state_t blank() {
    vehicle_state_t s = {};
    s.rpm = VEH_UNKNOWN_U16; s.speed_kph = VEH_UNKNOWN_U16; s.coolant_c = VEH_UNKNOWN_I16;
    s.intake_c = VEH_UNKNOWN_I16; s.load_pct = VEH_UNKNOWN_U16; s.throttle_pct = VEH_UNKNOWN_U16;
    s.map_kpa = VEH_UNKNOWN_U16; s.batt_mv = VEH_UNKNOWN_U16;
    s.link = VEH_LINK_RUNNING;
    return s;
}

// Triangle wave 0..1000 with the given period.
int32_t tri(uint32_t t, uint32_t period) {
    const uint32_t p = t % period;
    const uint32_t half = period / 2;
    return static_cast<int32_t>((p < half ? p : period - p) * 1000 / half);
}

vehicle_state_t drive(uint32_t t, bool hot) {
    vehicle_state_t s = blank();
    const int32_t speed = tri(t, 40000) * 120 / 1000; // 0..120 km/h over 40 s
    // Crude 5-speed model: gear by speed, rpm from road speed.
    static const int32_t kRpmPerKph[5] = {85, 52, 36, 28, 23};
    int g = speed < 15 ? 0 : speed < 35 ? 1 : speed < 60 ? 2 : speed < 90 ? 3 : 4;
    s.speed_kph = static_cast<uint16_t>(speed);
    s.rpm = static_cast<uint16_t>(speed < 3 ? 750 : 800 + speed * kRpmPerKph[g] - (g ? 0 : 0));
    if (s.rpm > 6500) s.rpm = 6500;
    int32_t coolant = 40 + static_cast<int32_t>(t / 1000) * 2;
    if (coolant > 90) coolant = 90;
    if (hot) coolant = 92 + static_cast<int32_t>(t / 1000);
    if (coolant > 118) coolant = 118;
    s.coolant_c = static_cast<int16_t>(coolant);
    s.intake_c = 32;
    s.load_pct = static_cast<uint16_t>(20 + tri(t, 8000) * 60 / 1000);
    s.throttle_pct = static_cast<uint16_t>(8 + tri(t, 6000) * 50 / 1000);
    s.map_kpa = static_cast<uint16_t>(35 + tri(t, 8000) * 60 / 1000);
    s.batt_mv = 14100;
    s.protocol = '6'; s.pid_count = 14; s.err_count = 0;
    return s;
}
} // namespace

vehicle_state_t make_fixture(Scenario sc, uint32_t t) {
    switch (sc) {
    case Scenario::Drive: return drive(t, false);
    case Scenario::Overtemp: return drive(t + 20000, true);
    case Scenario::Lost: {
        vehicle_state_t s = drive(t, false);
        if ((t / 4000) % 2) { s.link = VEH_LINK_LOST; s.stale = true; }
        return s;
    }
    case Scenario::Idle: {
        vehicle_state_t s = blank();
        s.rpm = 740 + (t / 300) % 30; s.speed_kph = 0; s.coolant_c = 88; s.intake_c = 30;
        s.load_pct = 22; s.throttle_pct = 0; s.map_kpa = 34; s.batt_mv = 13900;
        s.protocol = '6'; s.pid_count = 14;
        return s;
    }
    default: {
        vehicle_state_t s = blank();
        s.link = VEH_LINK_INIT;
        return s;
    }
    }
}
