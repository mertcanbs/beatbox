#include "processor/audition.h"

#include <algorithm>
#include <cmath>

namespace beatbox {

namespace {

constexpr double kPreRoll = 0.01; // s before the onset, which may sit a frame late
constexpr double kTail = 0.03;    // s after the gesture's end
constexpr double kFade = 0.003;   // s

}

void Audition::start(const Snapshot& snapshot, int voice) noexcept {
    stop();
    const Take* t = snapshot.take.get();
    const Analysis* a = snapshot.analysis.get();
    if (t == nullptr || a == nullptr || rate <= 0 || t->sampleRate <= 0 || voice < 0
        || static_cast<size_t>(voice) >= a->voices.size())
        return;
    const int g = a->voices[static_cast<size_t>(voice)].exemplar;
    if (g < 0 || static_cast<size_t>(g) >= a->gestures.size())
        return;
    const Gesture& gesture = a->gestures[static_cast<size_t>(g)];
    const auto size = static_cast<double>(t->samples.size());
    begin = std::clamp((gesture.onset - kPreRoll) * t->sampleRate, 0.0, size);
    end = std::clamp((gesture.end + kTail) * t->sampleRate, begin, size - 1);
    if (end - begin < 2)
        return;
    position = begin;
    step = t->sampleRate / rate;
    fade = std::max(1.0, kFade * t->sampleRate);
    take = t;
}

void Audition::render(juce::AudioBuffer<float>& buffer) noexcept {
    if (take == nullptr)
        return;
    const float* src = take->samples.data();
    const int channels = buffer.getNumChannels();
    float* const* out = buffer.getArrayOfWritePointers();
    const int n = buffer.getNumSamples();
    for (int i = 0; i < n && position < end; ++i, position += step) {
        const auto k = static_cast<size_t>(position);
        const auto frac = static_cast<float>(position - static_cast<double>(k));
        const float gain = static_cast<float>(std::min({1.0, (position - begin) / fade, (end - position) / fade}));
        const float s = gain * (src[k] + frac * (src[k + 1] - src[k]));
        for (int c = 0; c < channels; ++c)
            out[c][i] += s;
    }
    if (position >= end)
        take = nullptr;
}

}
