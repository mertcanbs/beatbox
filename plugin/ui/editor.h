#pragma once

#include "processor/processor.h"
#include "ui/controls.h"
#include "ui/popover.h"
#include "ui/stage.h"
#include "ui/theme.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace beatbox {

namespace test {
struct EditorProbe;
}

// The whole product on one screen. Holds nothing that outlives it: everything it shows comes from the Session and the
// parameters, so it can close and reopen while the audio runs on.
class Editor final : public juce::AudioProcessorEditor,
                     public juce::FileDragAndDropTarget,
                     private juce::ChangeListener,
                     private juce::Timer {
public:
    static constexpr int kWidth = 760, kHeight = 440, kMinWidth = 640, kMinHeight = 380;

    explicit Editor(Processor& p);
    ~Editor() override;

    void paint(juce::Graphics& g) override;
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;
    void visibilityChanged() override;
    void parentHierarchyChanged() override { visibilityChanged(); }

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray&, int, int) override;
    void fileDragExit(const juce::StringArray&) override;
    void filesDropped(const juce::StringArray& files, int, int) override;

private:
    friend struct test::EditorProbe;

    void changeListenerCallback(juce::ChangeBroadcaster*) override { refresh(); }
    void timerCallback() override;
    void refresh(); // pulls state and snapshot from the session
    void toggleRecording();
    void showDrumPicker(int voice, Drum current, juce::Rectangle<int> anchor);
    void showSettings();
    juce::Rectangle<int> dialLabelArea() const;

    Session& session;
    juce::AudioProcessorValueTreeState& parameters;
    const bool standalone;
    theme::LookAndFeel look;

    RecordButton record;
    FlatButton loop;
    FlatButton half;
    FlatButton twice;
    MidiHandle midi;
    FlatButton menu;
    Stage stage;
    juce::Slider dial;
    juce::AudioProcessorValueTreeState::SliderAttachment dialAttachment;
    Popover popover;
    juce::TooltipWindow tooltips{this, 700};

    std::shared_ptr<const Snapshot> shown;
    std::weak_ptr<const Analysis> pickerFor; // the take the open drum picker belongs to
    juce::String tempoText;
    juce::Rectangle<int> tempoArea;
    bool ready = false;
    bool dropHover = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Editor)
};

}
