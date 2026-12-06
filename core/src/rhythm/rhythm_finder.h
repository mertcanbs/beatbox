#pragma once

#include "beatbox/stages.h"

#include <memory>

namespace beatbox {

struct RhythmFinderConfig {
    double fallbackBpm = 120;
};

std::unique_ptr<RhythmFinder> makeRhythmFinder(const RhythmFinderConfig& config);

}
