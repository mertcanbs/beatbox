#pragma once

#include "processor/processor.h"

#include <beatbox/engine.h>

#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace beatbox::test {

// A prepared Processor driven with synthetic stereo blocks, no host. Every processBlock runs under an
// AllocationCounter; allocations() is the total.
class PluginHarness {
public:
    static constexpr int kBlock = 512;

    // profile: the profile file; none by default.
    explicit PluginHarness(double sampleRate = 48000, Engine engine = {}, juce::File profile = {});

    Processor& processor() noexcept { return *plugin; }
    Session& session() noexcept { return plugin->session(); }
    double sampleRate() const noexcept { return rate; }
    int allocations() const noexcept { return allocs; }
    // MIDI output of every block so far, stamped in samples since the harness started.
    const juce::MidiBuffer& midiOut() const noexcept { return output; }

    // Plays mono audio as identical left and right input, in kBlock blocks; returns the left output.
    std::vector<float> play(std::span<const float> mono);
    std::vector<float> playSilence(double seconds);
    // startRecording, play, stopRecording, one more block so the audio thread sees the stop.
    void record(std::span<const float> mono);
    void setParameter(const juce::ParameterID& id, float value); // value in the parameter's own range

private:
    double rate;
    std::unique_ptr<Processor> plugin;
    juce::AudioBuffer<float> buffer{2, kBlock};
    juce::MidiBuffer midi; // room reserved, as hosts do
    juce::MidiBuffer output;
    int played = 0;
    int allocs = 0;
};

// Polls until condition holds or timeout passes.
bool waitFor(const std::function<bool()>& condition, double timeoutSeconds = 30);

// A take with clear, distinct sounds: thumps and noise bursts alternating, as "bom ts bom ts".
std::vector<float> clearTake(double sampleRate);

}
