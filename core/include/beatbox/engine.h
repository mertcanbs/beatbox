#pragma once

#include "beatbox/profile.h"
#include "beatbox/stages.h"
#include "beatbox/types.h"

#include <optional>

namespace beatbox {

// Runs the stages. Const and cheap to copy; safe to share between threads.
class Engine {
public:
    Engine();                       // default stages
    explicit Engine(Stages stages); // null members get the defaults

    // Once per take: resample to kAnalysisRate, segment, describe, group, find the grid.
    Analysis analyze(const Take& take, std::optional<HostTiming> host = {}) const;
    // On every setting change: apply tempoShift to the grid, interpret, enforce overrides, arrange.
    Pattern arrange(const Analysis& analysis, const ArrangeSettings& settings, const Profile& profile) const;

private:
    Stages stages;
};

}
