#pragma once

#include "beatbox/stages.h"

#include <memory>

namespace beatbox {

struct DescriberConfig {};

std::unique_ptr<Describer> makeDescriber(const DescriberConfig& config);

}
