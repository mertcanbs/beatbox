#pragma once

#include "beatbox/profile.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace beatbox {

// distance() convention: renditions of one sound < 0.2, different sounds > 1.0.
inline constexpr float kKernelRadius = 0.8f; // match and conflict reach; beyond it a sound is unrelated
inline constexpr float kMergeRadius = 0.2f;  // a same-drum entry this close absorbs the new evidence
inline constexpr float kSaturation = 0.5f;   // affinity = 1 - exp(-evidence / kSaturation): 1.0 -> 0.86, 0.25 -> 0.39
inline constexpr float kConflict = 2.0f;     // a weight-1 correction erases other drums' entries within ~0.45
inline constexpr float kMaxWeight = 4.0f;    // per entry
inline constexpr float kMinWeight = 0.01f;   // below this an entry is dropped
inline constexpr std::size_t kMaxEntries = 256;
inline constexpr int kProfileVersion = 1;

struct ProfileEntry {
    Descriptor voice;
    float weight = 0;
    Drum drum = Drum::Kick;
    std::uint64_t stamp = 0; // learn order: higher is newer
};

struct Profile::Impl {
    std::vector<ProfileEntry> entries;
    std::uint64_t clock = 0; // stamp of the newest entry

    // Drops the entries with the lowest weight, aged by how long ago they were last reinforced; never the newest.
    void evictToCap();
};

// Scalar Descriptor fields, shared by blending and JSON. Names are the JSON keys.
struct DescriptorField {
    std::string_view name;
    float Descriptor::* member;
};
inline constexpr DescriptorField kDescriptorFields[] = {
    {"brightness", &Descriptor::brightness}, {"attackBrightness", &Descriptor::attackBrightness},
    {"noisiness", &Descriptor::noisiness},   {"voicing", &Descriptor::voicing},
    {"pitch", &Descriptor::pitch},           {"attack", &Descriptor::attack},
    {"decay", &Descriptor::decay},           {"duration", &Descriptor::duration},
    {"lowEnergy", &Descriptor::lowEnergy},   {"trillRate", &Descriptor::trillRate},
};

inline constexpr std::string_view kDrumNames[kDrumCount] = {"kick",    "snare",  "rim",    "closedHat", "openHat",
                                                            "tomHigh", "tomMid", "tomLow", "crash"};

bool isFinite(const Descriptor& d);

}
