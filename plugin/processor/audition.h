#pragma once

#include "processor/snapshot.h"

#include <juce_audio_basics/juce_audio_basics.h>

namespace beatbox {

// Plays one voice's exemplar slice of the take into the output. Audio thread only; reads the take in place, so the
// caller must stop() it before the snapshot holding that take can be released.
class Audition {
public:
    void prepare(double hostRate) noexcept { rate = hostRate; }
    void start(const Snapshot& snapshot, int voice) noexcept;
    void stop() noexcept { take = nullptr; }
    const Take* playing() const noexcept { return take; }
    void render(juce::AudioBuffer<float>& buffer) noexcept; // adds to every channel

private:
    const Take* take = nullptr;
    double rate = 0;
    double position = 0; // in take samples
    double begin = 0;
    double end = 0;
    double step = 1; // take samples per output sample
    double fade = 1; // take samples
};

}
