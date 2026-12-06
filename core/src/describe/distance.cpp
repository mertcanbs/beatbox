#include "describe/describer.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace beatbox {

namespace {

// Band levels in dB relative to the loudest band, floored at -floorDb, mapped to 0..1. Bands are square roots of energy
// shares, so 20 log10.
std::array<float, kBandCount> levels(const Descriptor& d, float floorDb) {
    std::array<float, kBandCount> l;
    float top = -1e9f;
    for (size_t i = 0; i < l.size(); ++i)
        top = std::max(top, l[i] = 20 * std::log10(std::max(d.bands[i], 1e-10f)));
    for (float& v : l)
        v = std::max(0.0f, v - top + floorDb) / floorDb;
    return l;
}

}

float distance(const Descriptor& a, const Descriptor& b, const DistanceConfig& c) {
    const auto la = levels(a, c.bandFloorDb), lb = levels(b, c.bandFloorDb);
    float inner = 0, outer = 0;
    for (int i = 0; i < kBandCount; ++i) {
        const float d = la[static_cast<size_t>(i)] - lb[static_cast<size_t>(i)];
        (i >= c.formantFirst && i <= c.formantLast ? inner : outer) += d * d;
    }
    float sum = c.formantBands * c.formantBands * inner + c.outerBands * c.outerBands * outer;
    const auto add = [&sum](float weight, float delta) { sum += weight * weight * delta * delta; };
    add(c.brightness, a.brightness - b.brightness);
    add(c.attackBrightness, a.attackBrightness - b.attackBrightness);
    add(c.noisiness, a.noisiness - b.noisiness);
    add(c.voicing, a.voicing - b.voicing);
    add(c.lowEnergy, a.lowEnergy - b.lowEnergy);
    if (a.pitch > 0 && b.pitch > 0)
        add(c.pitch * std::min(a.voicing, b.voicing), std::log2(a.pitch / b.pitch));
    if (a.duration > 0 && b.duration > 0)
        add(c.duration, std::log2(a.duration / b.duration));
    return std::sqrt(sum);
}

float distance(const Descriptor& a, const Descriptor& b) { return distance(a, b, DistanceConfig{}); }

}
