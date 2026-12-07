#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace beatbox {

using IconFn = juce::Path (*)(juce::Rectangle<float>);

// A flat button: an icon, a label, or both. Toggled, it sits on a soft pill.
class FlatButton final : public juce::Button {
public:
    FlatButton(const juce::String& title, IconFn icon, const juce::String& label = {});

    void setIcon(IconFn fn) {
        if (icon != fn) {
            icon = fn;
            repaint();
        }
    }
    void setColour(juce::Colour c) {
        colour = c;
        repaint();
    }
    void setIconSize(float size) { iconSize = size; }
    int preferredWidth(int height) const;

    void paintButton(juce::Graphics& g, bool highlighted, bool down) override;

private:
    IconFn icon;
    juce::String label;
    juce::Colour colour;
    float iconSize = 20;
};

// The focal point: a red disc that turns into a stop button while recording, with a halo that breathes with the
// input level.
class RecordButton final : public juce::Button {
public:
    RecordButton();

    void setRecording(bool on);
    void setLevel(float linear); // input peak, 0..1
    int preferredWidth(int height) const;

    void paintButton(juce::Graphics& g, bool highlighted, bool down) override;

private:
    bool recording = false;
    float level = 0; // smoothed, 0..1 on a dB scale
};

// "MIDI": dragged out, it hands the pattern to the host or the desktop as a .mid file.
class MidiHandle final : public juce::Component, public juce::SettableTooltipClient {
public:
    explicit MidiHandle(std::function<juce::File()> exporter);

    int preferredWidth() const;

    void paint(juce::Graphics& g) override;
    void mouseEnter(const juce::MouseEvent&) override { repaint(); }
    void mouseExit(const juce::MouseEvent&) override { repaint(); }
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent&) override;

private:
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    std::function<juce::File()> exporter;
    bool dragging = false;
};

}
