#pragma once

#include "beatbox/stages.h"

#include <memory>

namespace beatbox {

struct ArrangerConfig {
    double noteLength = 0.25; // quarter notes
};

std::unique_ptr<Arranger> makeArranger(const ArrangerConfig& config);

}
