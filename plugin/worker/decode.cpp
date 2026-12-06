#include "worker/decode.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace beatbox {

std::optional<Take> decodeAudioFile(juce::AudioFormatManager& formats, const juce::File& file, double maxSeconds) {
    const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (reader == nullptr || reader->sampleRate <= 0 || reader->numChannels == 0)
        return std::nullopt;
    const auto limit = static_cast<juce::int64>(std::ceil(maxSeconds * reader->sampleRate));
    const auto length = static_cast<int>(std::clamp<juce::int64>(reader->lengthInSamples, 0, limit));
    const auto channels = static_cast<int>(reader->numChannels);
    juce::AudioBuffer<float> audio(channels, length);
    if (!reader->read(&audio, 0, length, 0, true, true))
        return std::nullopt;

    Take take{std::vector<float>(static_cast<size_t>(length)), reader->sampleRate};
    const float scale = 1.0f / static_cast<float>(channels);
    for (int c = 0; c < channels; ++c) {
        const float* src = audio.getReadPointer(c);
        for (int i = 0; i < length; ++i)
            take.samples[static_cast<size_t>(i)] += src[i] * scale;
    }
    return take;
}

}
