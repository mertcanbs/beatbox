#pragma once

#include "processor/snapshot.h"
#include "ui/controls.h"
#include "ui/lanes.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace beatbox {

// The middle of the window: the friendly first line, the live input while recording, a shimmer while analysing, and
// the lanes once a pattern is ready.
class Stage final : public juce::Component, public juce::TooltipClient {
public:
    enum class Mode { Empty, Recording, Analysing, Ready };

    static constexpr int kInset = 8;        // the stage reaches this far into the margin, for the lane names' hover
    static constexpr int kLabelWidth = 140; // lane names and audition buttons, kInset included; then the grid

    Stage();
    ~Stage() override;

    std::function<void(int voice, Drum current, juce::Rectangle<int> anchor)> onPickDrum; // anchor in Stage
    std::function<void(int voice)> onAudition;

    void setMode(Mode m);
    Mode mode() const noexcept { return current; }
    void setSnapshot(std::shared_ptr<const Snapshot> snap); // null clears the lanes
    // One animation frame: the playhead (pattern beats, -1 off), the input peak and the recorded seconds. True while
    // something still moves.
    bool tick(double playhead, float inputPeak, double recordedSeconds);
    bool noInput() const noexcept { return silent; }
    int gridX() const noexcept { return kLabelWidth; }

    void paint(juce::Graphics& g) override;
    void resized() override;
    juce::String getTooltip() override;

private:
    class LaneName;

    struct Row {
        float y = 0, height = 0;
    };

    void rebuildLaneControls();
    void layoutLanes();
    void paintEmpty(juce::Graphics& g);
    void paintRecording(juce::Graphics& g);
    void paintAnalysing(juce::Graphics& g);
    void paintLanes(juce::Graphics& g);
    float beatX(double beat) const noexcept;
    juce::Rectangle<int> playheadStrip(double beat) const;

    Mode current = Mode::Empty;
    std::shared_ptr<const Snapshot> snapshot;
    std::vector<Lane> lanes;
    std::vector<Row> rows;
    std::vector<std::unique_ptr<juce::Component>> laneControls;
    double playhead = -1;

    static constexpr size_t kHistory = 512;
    std::array<float, kHistory> history{}; // recent input peaks, 0..1 on a dB scale; a ring
    size_t historyAt = 0;
    float pendingPeak = 0;
    int frame = 0;
    double seconds = 0;
    double advancedAt = 0; // ms, when recordedSeconds last moved
    double heardAt = 0;    // ms, when the input last carried any signal
    double recordingSince = 0;
    bool silent = false;
};

}
