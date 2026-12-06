#pragma once

#include "beatbox/stages.h"

#include <memory>

namespace beatbox {

struct ContextPriorConfig {};

std::unique_ptr<ContextPrior> makeContextPrior(const ContextPriorConfig& config);

}
