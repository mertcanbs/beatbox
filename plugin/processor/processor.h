#pragma once

#include "processor/midi_mirror.h"
#include "processor/session.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace beatbox {

class Engine;

// The plugin shell: owns the parameters and the Session, and drives the Session's audio side from processBlock.
// The editor gets session() and parameters(), nothing else.
class Processor final : public juce::AudioProcessor {
public:
    Processor();
    // Tests inject stages and a profile file (juce::File(): none).
    explicit Processor(Engine engine, juce::File profile = ProfileStore::defaultFile());
    ~Processor() override;

    Session& session() noexcept { return sessionImpl; }
    juce::AudioProcessorValueTreeState& parameters() noexcept { return apvts; }

    void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    // The parameters, the session's take (FLAC) and its settings, behind a version tag. Restoring queues the take for
    // the worker and returns at once; corrupt, truncated or unknown state restores the session to Empty.
    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

private:
    juce::AudioProcessorValueTreeState apvts;
    Session sessionImpl;                    // after apvts: reads its parameters
    std::unique_ptr<MidiMirror> midiMirror; // the Standalone's virtual MIDI port, where the OS has them

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Processor)
};

}
