#pragma once

#include "beatbox/stages.h"

#include <memory>

namespace beatbox {

// Average-linkage clustering on distance(). Merges below sameBelow always happen, merges above distinctAbove never
// (unless needed to stay within maxVoices); in between, the cut goes at the largest height ratio, the band edges
// counting as heights. The band sits low between "same" (~0.2) and "different" (~1.0), biasing towards splitting.
struct GrouperConfig {
    float sameBelow = 0.25f;
    float distinctAbove = 0.6f;
    int maxVoices = 8;
};

std::unique_ptr<Grouper> makeGrouper(const GrouperConfig& config);

}
