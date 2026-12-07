#include "processor/processor.h"

#include "processor/parameters.h"
#include "ui/editor.h"

#include <beatbox/engine.h>

#if JucePlugin_Build_Standalone
#include <juce_audio_utils/juce_audio_utils.h>
// Needs juce_audio_utils first.
#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>
#endif

namespace beatbox {

namespace {

constexpr int kStateMagic = 0x53784242; // "BBxS"
constexpr int kStateVersion = 1;

}

Processor::Processor() : Processor(Engine{}) {}

Processor::Processor(Engine engine, juce::File profile)
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "Beatbox", param::layout()),
      sessionImpl(std::move(engine), std::move(profile), *apvts.getRawParameterValue(param::dial.getParamID()),
                  *apvts.getRawParameterValue(param::preview.getParamID()),
                  *apvts.getRawParameterValue(param::previewLevel.getParamID())) {
    // The Standalone plays through the computer's own speakers: passing the microphone on would feed back. Only the
    // preview kit and the audition are heard there.
    if (wrapperType == wrapperType_Standalone) {
        sessionImpl.setMonitoring(false);
        midiMirror = MidiMirror::openVirtualPort(JucePlugin_Name);
    }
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

juce::AudioProcessorEditor* Processor::createEditor() {
#if JucePlugin_Build_Standalone
    // JUCE's Standalone mutes the input of an effect by default against feedback, so the first take would be silent,
    // and offers to unmute in a banner. Nothing feeds back here (see the constructor). The window asks for the editor
    // after the device is open and before it decides on the banner, so unmuting here also keeps the banner away.
    if (wrapperType == wrapperType_Standalone)
        if (auto* holder = juce::StandalonePluginHolder::getInstance())
            holder->getMuteInputValue().setValue(false);
#endif
    return new Editor(*this);
}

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
