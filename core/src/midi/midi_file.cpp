#include "beatbox/midi.h"

#include <array>

namespace beatbox {

int gmNote(Drum drum) {
    static constexpr std::array<int, kDrumCount> notes{36, 38, 37, 42, 46, 50, 47, 43, 49};
    return notes[static_cast<size_t>(drum)];
}

// Stub: no file yet.
std::vector<std::uint8_t> toMidiFile(const Pattern&) { return {}; }

}
