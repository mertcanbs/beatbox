#include "prior/context_prior.h"

namespace beatbox {

namespace {

// Stub: every drum equally likely anywhere.
class FlatPrior final : public ContextPrior {
public:
    explicit FlatPrior(const ContextPriorConfig&) {}

    float voiceScore(Drum, const VoiceContext&) const override { return 0; }
    float pairScore(Drum, Drum) const override { return 0; }
};

}

std::unique_ptr<ContextPrior> makeContextPrior(const ContextPriorConfig& config) {
    return std::make_unique<FlatPrior>(config);
}

std::unique_ptr<ContextPrior> makeContextPrior() { return makeContextPrior(ContextPriorConfig{}); }

}
