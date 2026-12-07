#pragma once

#include <beatbox/types.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <optional>

namespace beatbox {

// Decodes an audio file, mixed to mono at the file's own rate and cut to its first maxSeconds. Empty when the file
// cannot be read.
std::optional<Take> decodeAudioFile(juce::AudioFormatManager& formats, const juce::File& file, double maxSeconds);

}
