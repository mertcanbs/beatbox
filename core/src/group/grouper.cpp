#include "group/grouper.h"

namespace beatbox {

namespace {

// Stub: every gesture in one voice, described by the first.
class SingleGrouper final : public Grouper {
public:
    explicit SingleGrouper(const GrouperConfig&) {}

    std::vector<Voice> group(std::span<const Descriptor> descriptors) const override {
        if (descriptors.empty())
            return {};
        Voice voice;
        voice.gestures.resize(descriptors.size());
        for (size_t i = 0; i < descriptors.size(); ++i)
            voice.gestures[i] = static_cast<int>(i);
        voice.centroid = descriptors[0];
        return {voice};
    }
};

}

std::unique_ptr<Grouper> makeGrouper(const GrouperConfig& config) { return std::make_unique<SingleGrouper>(config); }

std::unique_ptr<Grouper> makeGrouper() { return makeGrouper(GrouperConfig{}); }

}
