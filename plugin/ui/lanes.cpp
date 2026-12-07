#include "ui/lanes.h"

#include <algorithm>
#include <array>

namespace beatbox {

std::vector<Lane> lanesOf(const Pattern& pattern) {
    const int voices = static_cast<int>(pattern.voiceDrums.size());
    std::vector<Lane> lanes(static_cast<size_t>(voices));
    for (int v = 0; v < voices; ++v) {
        lanes[static_cast<size_t>(v)].drum = pattern.voiceDrums[static_cast<size_t>(v)];
        lanes[static_cast<size_t>(v)].voice = v;
    }
    std::array<int, kDrumCount> implied;
    implied.fill(-1);
    for (int i = 0; i < static_cast<int>(pattern.notes.size()); ++i) {
        const Note& n = pattern.notes[static_cast<size_t>(i)];
        if (n.voice >= 0 && n.voice < voices) {
            lanes[static_cast<size_t>(n.voice)].notes.push_back(i);
            continue;
        }
        int& at = implied[static_cast<size_t>(n.drum)];
        if (at < 0) {
            at = static_cast<int>(lanes.size());
            lanes.push_back({n.drum, -1, {}});
        }
        lanes[static_cast<size_t>(at)].notes.push_back(i);
    }
    // Implied sorts after the voices of its drum: voice -1 compared as unsigned is the largest.
    std::stable_sort(lanes.begin(), lanes.end(), [](const Lane& a, const Lane& b) {
        return a.drum != b.drum ? a.drum < b.drum : static_cast<unsigned>(a.voice) < static_cast<unsigned>(b.voice);
    });
    return lanes;
}

}
