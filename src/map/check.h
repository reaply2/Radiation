#pragma once
#include "map/document.h"

namespace spline {

// Limits from src/qcommon/qfiles.h, the same in both games.
struct MapLimits {
    std::size_t brushes = 16384;      // MAX_MAP_BRUSHES
    std::size_t brush_models = 2048;  // MAX_MAP_MODELS
    std::size_t entities = 4096;      // MAX_MAP_ENTITIES
};

// Problems that a mapper should know about. Milestone 3 adds more checks.
std::vector<Diagnostic> check_map(const MapContent& map, const MapLimits& limits = {});

} // namespace spline
