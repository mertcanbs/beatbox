#include "processor/parameters.h"

namespace beatbox::param {

juce::AudioProcessorValueTreeState::ParameterLayout layout() {
    return {std::make_unique<juce::AudioParameterFloat>(dial, "Dial", juce::NormalisableRange<float>(0, 1), 0.5f),
            std::make_unique<juce::AudioParameterBool>(preview, "Preview", true),
            std::make_unique<juce::AudioParameterFloat>(previewLevel, "Preview level",
                                                        juce::NormalisableRange<float>(0, 1), 0.7f)};
}

}
