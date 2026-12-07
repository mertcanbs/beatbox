#pragma once

#include <beatbox/types.h>

#include <vector>

namespace beatbox {

// One row of the pattern: a voice of the take, or the notes the arranger implied for one drum.
struct Lane {
    Drum drum = Drum::Kick;
    int voice = -1;         // -1: implied
    std::vector<int> notes; // indices into Pattern::notes, by beat

    bool implied() const noexcept { return voice < 0; }
    bool sameRow(const Lane& o) const noexcept { return drum == o.drum && voice == o.voice; }
};

// Every voice gets a lane, even one with no notes at this dial setting, so it can still be reassigned. Ordered by
// drum (kick, snare, rim, hats, toms, crash), a drum's voices first by voice, then its implied lane.
std::vector<Lane> lanesOf(const Pattern& pattern);

}
