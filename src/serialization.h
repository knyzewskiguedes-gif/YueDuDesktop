#pragma once
#include "core.h"
#include "json.hpp"
namespace reader {
State stateFromJson(const nlohmann::json& value);
nlohmann::json stateToJson(const State& state);
}
