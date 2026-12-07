#include "processor/midi_mirror.h"

#include <algorithm>
#include <initializer_list>
#include <limits>
#include <utility>

namespace beatbox {

MidiMirror::MidiMirror(Send s) : send(std::move(s)) { startTimer(1); }

MidiMirror::~MidiMirror() {
    stopTimer();
    sendDue(std::numeric_limits<double>::max());
    send(juce::MidiMessage::allNotesOff(10));
}

std::unique_ptr<MidiMirror> MidiMirror::openVirtualPort(const juce::String& name) {
    std::shared_ptr<juce::MidiOutput> port = juce::MidiOutput::createNewDevice(name);
    if (port == nullptr)
        return nullptr;
    return std::make_unique<MidiMirror>([port](const juce::MidiMessage& m) { port->sendMessageNow(m); });
}

void MidiMirror::push(const juce::MidiBuffer& midi, double sampleRate) noexcept {
    if (midi.isEmpty() || sampleRate <= 0)
        return;
    const double start = juce::Time::getMillisecondCounterHiRes();
    const double msPerSample = 1000 / sampleRate;
    for (const auto meta : midi) {
        if (meta.numBytes <= 0 || meta.numBytes > 3)
            continue; // sysex and the like are never produced
        const auto scope = fifo.write(1);
        if (scope.blockSize1 == 0)
            return;
        Event& e = events[static_cast<size_t>(scope.startIndex1)];
        e.due = start + meta.samplePosition * msPerSample;
        e.size = meta.numBytes;
        std::copy_n(meta.data, meta.numBytes, e.bytes.begin());
    }
}

void MidiMirror::hiResTimerCallback() { sendDue(juce::Time::getMillisecondCounterHiRes()); }

void MidiMirror::sendDue(double now) {
    int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
    fifo.prepareToRead(fifo.getNumReady(), start1, size1, start2, size2);
    int sent = 0;
    for (const auto [start, size] : {std::pair{start1, size1}, std::pair{start2, size2}})
        for (int i = start; i < start + size; ++i, ++sent) {
            const Event& e = events[static_cast<size_t>(i)];
            if (e.due > now) {
                fifo.finishedRead(sent);
                return;
            }
            send(juce::MidiMessage(e.bytes.data(), e.size));
        }
    fifo.finishedRead(sent);
}

}
