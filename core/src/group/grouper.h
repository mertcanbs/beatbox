#pragma once

#include "beatbox/stages.h"

#include <memory>

namespace beatbox {

struct GrouperConfig {};

std::unique_ptr<Grouper> makeGrouper(const GrouperConfig& config);

}
