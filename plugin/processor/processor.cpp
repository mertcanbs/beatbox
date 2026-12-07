#include "processor/processor.h"

#include "processor/parameters.h"
#include "ui/editor.h"

#include <beatbox/engine.h>

namespace beatbox {

namespace {

constexpr int kStateMagic = 0x53784242; // "BBxS"
constexpr int kStateVersion = 1;

}

Processor::Processor() : Processor(Engine{}) {}

Processor::Processor(Engine engine)
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "Beatbox", param::layout()),
      sessionImpl(std::move(engine), *apvts.getRawParameterValue(param::dial.getParamID()),
                  *apvts.getRawParameterValue(param::preview.getParamID()),
                  *apvts.getRawParameterValue(param::previewLevel.getParamID())) {
    if (wrapperType == wrapperType_Standalone)
        midiMirror = MidiMirror::openVirtualPort(JucePlugin_Name);
}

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
    if (midiMirror != nullptr)
        midiMirror->push(midi, getSampleRate());
}

juce::AudioProcessorEditor* Processor::createEditor() { return new Editor(*this); }

// Layout: magic, version, the parameters as XML text, then the session (processor/saved.h).
void Processor::getStateInformation(juce::MemoryBlock& destData) {
    const auto saved = sessionImpl.save();
    juce::MemoryOutputStream out(destData, false);
    out.preallocate((saved.take ? saved.take->flac.getSize() : 0) + 1024);
    out.writeInt(kStateMagic);
    out.writeInt(kStateVersion);
    const auto xml = apvts.copyState().createXml();
    out.writeString(xml ? xml->toString(juce::XmlElement::TextFormat().singleLine().withoutHeader()) : juce::String());
    writeSaved(saved, out);
}

void Processor::setStateInformation(const void* data, int sizeInBytes) {
    juce::MemoryInputStream in(data, static_cast<size_t>(std::max(sizeInBytes, 0)), false);
    if (in.getNumBytesRemaining() < 8 || in.readInt() != kStateMagic || in.readInt() != kStateVersion) {
        sessionImpl.restore({});
        return;
    }
    if (const auto xml = juce::parseXML(in.readString()); xml && xml->hasTagName(apvts.state.getType()))
        apvts.replaceState(juce::ValueTree::fromXml(*xml));
    auto saved = readSaved(in);
    sessionImpl.restore(saved ? std::move(*saved) : SavedSession{});
}

}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new beatbox::Processor(); }
