#pragma once

#include "beatbox/stages.h"

#include <memory>

namespace beatbox {

struct InterpreterConfig {
    Drum fallback = Drum::Snare;
};

std::unique_ptr<Interpreter> makeInterpreter(const InterpreterConfig& config);

}
