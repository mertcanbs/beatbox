#include "processor/parameters.h"

#include <cmath>

namespace beatbox::param {

juce::AudioProcessorValueTreeState::ParameterLayout layout() {
    // Shown as the gain it gives: the square of the value.
    const auto level = juce::AudioParameterFloatAttributes()
                           .withStringFromValueFunction([](float v, int) {
                               return juce::Decibels::toString(juce::Decibels::gainToDecibels(v * v), 1);
                           })
                           .withValueFromStringFunction([](const juce::String& text) {
                               return std::sqrt(juce::Decibels::decibelsToGain(text.getFloatValue()));
                           });
    return {std::make_unique<juce::AudioParameterFloat>(dial, "Dial", juce::NormalisableRange<float>(0, 1), 0.5f),
            std::make_unique<juce::AudioParameterBool>(preview, "Preview", true),
            std::make_unique<juce::AudioParameterFloat>(previewLevel, "Preview level",
                                                        juce::NormalisableRange<float>(0, 1), 0.7f, level)};
}

}
