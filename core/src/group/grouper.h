#pragma once

#include "beatbox/stages.h"

#include <memory>

namespace beatbox {

// Average-linkage clustering on distance(). Merges below sameBelow always happen, merges above distinctAbove never
// (unless needed to stay within maxVoices); in between, the cut goes at the largest height ratio, the band edges
// counting as heights. Measured on speech: one syllable p90 0.17 (0.32 with pitch wandering 20%), different syllables
// mostly 0.75..1.5. Two tight groups split above about sqrt(sameBelow * distinctAbove) = 0.39: biased towards
// splitting.
struct GrouperConfig {
    float sameBelow = 0.25f;
    float distinctAbove = 0.6f;
    int maxVoices = 8;
};

std::unique_ptr<Grouper> makeGrouper(const GrouperConfig& config);

}
