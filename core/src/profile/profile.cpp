#include "profile/profile_impl.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace beatbox {

namespace {

// Compact biweight: 1 at distance 0, smoothly 0 at kKernelRadius and beyond (NaN too).
float kernel(float d) {
    if (!(d < kKernelRadius))
        return 0;
    const float u = d / kKernelRadius;
    const float v = 1 - u * u;
    return v * v;
}

void blend(Descriptor& into, const Descriptor& from, float t) {
    for (const auto& field : kDescriptorFields)
        into.*field.member += (from.*field.member - into.*field.member) * t;
    for (size_t i = 0; i < into.bands.size(); ++i)
        into.bands[i] += (from.bands[i] - into.bands[i]) * t;
}

}

bool isFinite(const Descriptor& d) {
    for (const auto& field : kDescriptorFields)
        if (!std::isfinite(d.*field.member))
            return false;
    return std::all_of(d.bands.begin(), d.bands.end(), [](float b) { return std::isfinite(b); });
}

void Profile::Impl::evictToCap() {
    if (entries.size() <= kMaxEntries)
        return;
    const auto score = [this](const ProfileEntry& e) {
        if (e.stamp >= clock)
            return std::numeric_limits<float>::infinity();
        return e.weight / (1 + static_cast<float>(clock - e.stamp) / static_cast<float>(kMaxEntries));
    };
    std::nth_element(entries.begin(), entries.begin() + kMaxEntries - 1, entries.end(),
                     [&](const ProfileEntry& a, const ProfileEntry& b) { return score(a) > score(b); });
    entries.resize(kMaxEntries);
}

Profile::Profile() noexcept = default;
Profile::Profile(const Profile& other) : impl(other.impl ? std::make_unique<Impl>(*other.impl) : nullptr) {}
Profile::Profile(Profile&&) noexcept = default;
Profile& Profile::operator=(const Profile& other) {
    if (this != &other)
        impl = other.impl ? std::make_unique<Impl>(*other.impl) : nullptr;
    return *this;
}
Profile& Profile::operator=(Profile&&) noexcept = default;
Profile::~Profile() = default;

void Profile::learn(const Descriptor& voice, Drum drum, float weight) {
    if (!(weight >= kMinWeight) || static_cast<int>(drum) >= kDrumCount || !isFinite(voice))
        return;
    weight = std::min(weight, kMaxWeight);
    if (!impl)
        impl = std::make_unique<Impl>();
    auto& entries = impl->entries;
    const std::uint64_t stamp = ++impl->clock;

    // Contradicting entries nearby lose ground in proportion to the new evidence; a full-weight correction erases
    // them outright when close, so the latest correction wins.
    const float conflict = kConflict * std::min(weight, 1.0f);
    ProfileEntry* nearest = nullptr;
    float nearestDistance = kMergeRadius;
    bool weakened = false;
    for (auto& e : entries) {
        const float d = distance(voice, e.voice);
        if (e.drum != drum) {
            if (const float k = kernel(d); k > 0) {
                e.weight *= std::max(0.0f, 1 - conflict * k);
                weakened = true;
            }
        } else if (d <= nearestDistance) {
            nearestDistance = d;
            nearest = &e;
        }
    }

    if (nearest) {
        blend(nearest->voice, voice, weight / (nearest->weight + weight));
        nearest->weight = std::min(nearest->weight + weight, kMaxWeight);
        nearest->stamp = stamp;
    } else {
        entries.push_back({voice, weight, drum, stamp});
    }
    if (weakened)
        std::erase_if(entries, [](const ProfileEntry& e) { return e.weight < kMinWeight; });
    impl->evictToCap();
}

void Profile::unlearn(const Descriptor& voice, Drum drum, float weight) {
    if (!impl || !(weight > 0) || !isFinite(voice))
        return;
    // The entry learn() would merge into; merging only moved it closer to voice.
    auto& entries = impl->entries;
    auto nearest = entries.end();
    float nearestDistance = kMergeRadius;
    for (auto it = entries.begin(); it != entries.end(); ++it)
        if (it->drum == drum)
            if (const float d = distance(voice, it->voice); d <= nearestDistance) {
                nearestDistance = d;
                nearest = it;
            }
    if (nearest == entries.end())
        return;
    nearest->weight -= std::min(weight, kMaxWeight);
    if (nearest->weight < kMinWeight)
        entries.erase(nearest);
}

std::array<float, kDrumCount> Profile::match(const Descriptor& voice) const {
    std::array<float, kDrumCount> evidence{};
    if (!impl || !isFinite(voice))
        return evidence;
    for (const auto& e : impl->entries)
        evidence[static_cast<size_t>(e.drum)] += e.weight * kernel(distance(voice, e.voice));
    for (float& a : evidence)
        a = 1 - std::exp(-a / kSaturation);
    return evidence;
}

void Profile::clear() noexcept { impl.reset(); }

bool Profile::empty() const noexcept { return !impl || impl->entries.empty(); }

}
