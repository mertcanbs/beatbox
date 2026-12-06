#pragma once

#include "beatbox/types.h"

#include <cstdint>
#include <vector>

namespace beatbox {

int gmNote(Drum drum);                                        // General MIDI drum map
std::vector<std::uint8_t> toMidiFile(const Pattern& pattern); // Standard MIDI File bytes

}
