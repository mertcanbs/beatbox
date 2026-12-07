#pragma once

#include "ui/editor.h"

namespace beatbox::test {

// Reaches into the Editor for tests: nothing dispatches the message loop there, so they drive what change messages,
// the timer and clicks would.
struct EditorProbe {
    explicit EditorProbe(Editor& e) : editor(e) {}

    void refresh() { editor.refresh(); }
    void frame() { editor.timerCallback(); }
    bool animating() const { return editor.isTimerRunning(); }
    Stage& stage() { return editor.stage; }
    Popover& popover() { return editor.popover; }
    RecordButton& record() { return editor.record; }
    FlatButton& loop() { return editor.loop; }
    FlatButton& half() { return editor.half; }
    FlatButton& twice() { return editor.twice; }
    MidiHandle& midi() { return editor.midi; }
    juce::Slider& dial() { return editor.dial; }
    void openSettings() { editor.showSettings(); }
    void setDropHover(bool on) {
        editor.dropHover = on;
        editor.repaint();
    }

    // Lane controls, in lane order.
    std::vector<juce::Button*> laneNames() {
        return stageButtons([](const juce::String& t) { return t.endsWith(" lane"); });
    }
    std::vector<juce::Button*> auditions() {
        return stageButtons([](const juce::String& t) { return t == "Hear your sound"; });
    }

    Editor& editor;

private:
    template <typename Match> std::vector<juce::Button*> stageButtons(Match match) {
        std::vector<juce::Button*> found;
        for (auto* c : editor.stage.getChildren())
            if (auto* b = dynamic_cast<juce::Button*>(c); b != nullptr && match(b->getTitle()))
                found.push_back(b);
        return found;
    }
};

}
