#pragma once

#include <cstdint>
#include <string>

namespace zephyr::bot {

struct PlantHarvestPlan {
    std::string farm;
    std::string storage;
    std::string deposit;
    uint16_t seed = 0;
};

} // namespace zephyr::bot
