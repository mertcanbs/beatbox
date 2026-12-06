#include "beatbox/types.h"

#include <cmath>

namespace beatbox {

// Stub: unweighted Euclidean over the timbre fields.
float distance(const Descriptor& a, const Descriptor& b) {
    float sum = 0;
    const auto add = [&sum](float x, float y) { sum += (x - y) * (x - y); };
    add(a.brightness, b.brightness);
    add(a.attackBrightness, b.attackBrightness);
    add(a.noisiness, b.noisiness);
    add(a.voicing, b.voicing);
    add(a.lowEnergy, b.lowEnergy);
    for (int i = 0; i < kBandCount; ++i)
        add(a.bands[static_cast<size_t>(i)], b.bands[static_cast<size_t>(i)]);
    return std::sqrt(sum);
}

}
