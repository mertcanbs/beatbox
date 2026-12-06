#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace beatbox {

class Editor final : public juce::AudioProcessorEditor {
public:
    explicit Editor(juce::AudioProcessor& p);

    void paint(juce::Graphics& g) override;

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Editor)
};

}
