#include "describe/describer.h"

namespace beatbox {

namespace {

// Stub: duration only.
class BasicDescriber final : public Describer {
public:
    explicit BasicDescriber(const DescriberConfig&) {}

    Descriptor describe(std::span<const float>, const Gesture& gesture) const override {
        Descriptor d;
        d.duration = static_cast<float>(gesture.end - gesture.onset);
        return d;
    }
};

}

std::unique_ptr<Describer> makeDescriber(const DescriberConfig& config) {
    return std::make_unique<BasicDescriber>(config);
}

std::unique_ptr<Describer> makeDescriber() { return makeDescriber(DescriberConfig{}); }

}
