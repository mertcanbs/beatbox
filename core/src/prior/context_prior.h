#pragma once

#include "beatbox/stages.h"

#include <memory>

namespace beatbox {

struct ContextPriorConfig {
    // pairScore of two voices on the same drum ("ta" and "ra" both snare). Real kits have one part per drum, so the
    // data cannot say; a mild penalty against splitting one drum across voices.
    float sameDrumPair = -0.7f;
};

std::unique_ptr<ContextPrior> makeContextPrior(const ContextPriorConfig& config);

}
