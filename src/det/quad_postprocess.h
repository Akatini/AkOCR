#pragma once

#include "det.h"

std::optional<DetectedTextRegion> make_oriented_region(const DetProbabilityMap &map,
                                                       const std::vector<std::size_t> &component,
                                                       bool horizontal_box_accepted);
