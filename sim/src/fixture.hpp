#pragma once
// Scripted vehicle data for the simulator (no OBD): drive cycle, over-temp, link loss, unknown.
#include <cstdint>

#include "vehicle_state.h"

enum class Scenario { Drive, Overtemp, Lost, Unknown, Idle };
bool parse_scenario(const char *name, Scenario *out);
vehicle_state_t make_fixture(Scenario s, uint32_t elapsed_ms);
