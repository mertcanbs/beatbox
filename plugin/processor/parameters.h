#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

// Host-automatable parameters (APVTS). Session settings that are not parameters live in Session.
namespace beatbox::param {

inline const juce::ParameterID dial{"dial", 1};                 // 0 literal .. 1 produced, default 0.5
inline const juce::ParameterID preview{"preview", 1};           // preview kit on/off, default on
inline const juce::ParameterID previewLevel{"previewLevel", 1}; // linear gain 0..1, default 0.7

juce::AudioProcessorValueTreeState::ParameterLayout layout();

}
