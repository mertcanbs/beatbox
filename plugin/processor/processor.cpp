#include "processor/processor.h"

#include "processor/parameters.h"
#include "ui/editor.h"

#include <beatbox/engine.h>

namespace beatbox {

Processor::Processor() : Processor(Engine{}) {}

Processor::Processor(Engine engine)
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "Beatbox", param::layout()),
      sessionImpl(std::move(engine), *apvts.getRawParameterValue(param::dial.getParamID())) {}

Processor::~Processor() = default;

void Processor::prepareToPlay(double sampleRate, int) { sessionImpl.prepare(sampleRate); }

void Processor::releaseResources() {}

bool Processor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto in = layouts.getMainInputChannelSet();
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo()
           && (in == juce::AudioChannelSet::stereo() || in == juce::AudioChannelSet::mono());
}

void Processor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) {
    juce::ScopedNoDenormals noDenormals;
    midi.clear();
    const int inputs = getTotalNumInputChannels();
    // Output channels without an input hold garbage; a mono input is mirrored to both outputs.
    if (inputs == 0)
        buffer.clear();
    else if (inputs == 1 && buffer.getNumChannels() > 1)
        buffer.copyFrom(1, 0, buffer, 0, 0, buffer.getNumSamples());
    sessionImpl.process(buffer, midi, inputs, getPlayHead());
}

juce::AudioProcessorEditor* Processor::createEditor() { return new Editor(*this); }

// Parameters only for now; the session (take, settings) joins in #16.
void Processor::getStateInformation(juce::MemoryBlock& destData) {
    if (const auto xml = apvts.copyState().createXml())
        copyXmlToBinary(*xml, destData);
}

void Processor::setStateInformation(const void* data, int sizeInBytes) {
    if (const auto xml = getXmlFromBinary(data, sizeInBytes); xml && xml->hasTagName(apvts.state.getType()))
        apvts.replaceState(juce::ValueTree::fromXml(*xml));
}

}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new beatbox::Processor(); }
