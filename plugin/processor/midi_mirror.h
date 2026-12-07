#pragma once

#include <juce_audio_devices/juce_audio_devices.h>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>

namespace beatbox {

// Mirrors MIDI output to a virtual port (the Standalone's). The audio thread queues each event with its due time, and
// a timer thread sends it then, so the audio thread makes no system call. Events land within about a millisecond of
// their block's wall-clock time; nothing compensates for audio output latency.
class MidiMirror final : private juce::HighResolutionTimer {
public:
    using Send = std::function<void(const juce::MidiMessage&)>;

    explicit MidiMirror(Send send); // `send` runs on the timer thread
    ~MidiMirror() override;         // sends what is still queued, then all notes off on channel 10

    // A port other apps see as a MIDI source named `name`; null where the OS has no virtual ports.
    static std::unique_ptr<MidiMirror> openVirtualPort(const juce::String& name);

    // Audio thread. Events beyond the queue's room are dropped.
    void push(const juce::MidiBuffer& midi, double sampleRate) noexcept;

private:
    static constexpr int kCapacity = 1024;

    struct Event {
        double due = 0; // Time::getMillisecondCounterHiRes()
        std::array<std::uint8_t, 3> bytes{};
        int size = 0;
    };

    void hiResTimerCallback() override;
    void sendDue(double now);

    Send send;
    juce::AbstractFifo fifo{kCapacity};
    std::array<Event, kCapacity> events;
};

}
