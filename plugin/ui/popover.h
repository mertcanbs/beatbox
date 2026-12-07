#pragma once

#include <beatbox/types.h>

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>
#include <memory>
#include <vector>

namespace beatbox {

// A small panel over the editor, drawn in the editor itself (no separate window, so it scales and looks the same in
// every host). A click outside it or Escape closes it.
class Popover final : public juce::Component {
public:
    Popover();

    // Shows content beside anchor (in this component's parent), below it when there is room.
    void show(std::unique_ptr<juce::Component> content, juce::Rectangle<int> anchor);
    void close();
    bool isOpen() const noexcept { return content != nullptr; }
    juce::Component* contentComponent() const noexcept { return content.get(); }

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    bool keyPressed(const juce::KeyPress& key) override;

private:
    std::unique_ptr<juce::Component> content;
    juce::Rectangle<int> panel;
};

// The nine drums by family; the current one is marked.
class DrumPicker final : public juce::Component {
public:
    DrumPicker(Drum current, std::function<void(Drum)> choose);
    void resized() override;

private:
    std::vector<std::unique_ptr<juce::Button>> chips;
};

// Preview on/off and level, bound to their parameters.
class PreviewSettings final : public juce::Component {
public:
    explicit PreviewSettings(juce::AudioProcessorValueTreeState& parameters);
    ~PreviewSettings() override;
    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    class Switch;
    std::unique_ptr<Switch> toggle;
    juce::Slider level;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> toggleAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> levelAttachment;
};

}
