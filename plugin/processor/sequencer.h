#pragma once

#include <beatbox/types.h>

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <cstdint>

namespace beatbox {

// Receives every note-on the sequencer plays, on the audio thread, in time order within a block. Drums are one-shots,
// so note-offs are not passed on. Implementations must not allocate, lock or block.
class DrumSink {
public:
    virtual void hit(Drum drum, std::uint8_t velocity, int sampleOffset) noexcept = 0;

protected:
    ~DrumSink() = default;
};

// Host transport for one block; `playing` only with a tempo and a position.
struct Transport {
    bool playing = false;
    double bpm = 0;
    double ppq = 0; // host quarter-note position at the block's first sample
};

// Loops a Pattern sample-accurately into MIDI channel 10 (General MIDI notes). Free-running at the pattern's tempo
// while the transport is stopped; while it runs, follows the host's tempo and position, with pattern beat 0 at
// `anchor` (a host quarter-note position) modulo the pattern length. A new pattern takes over at the same position;
// notes already sounding still end at their own time, so nothing sticks. Audio thread only, never allocates (given a
// MidiBuffer with room).
class Sequencer {
public:
    static constexpr int kChannel = 10;

    Sequencer();

    void prepare(double sampleRate) noexcept { rate = sampleRate; } // audio thread stopped

    // `pattern` null stops playback, ending any sounding notes; it only has to stay valid for the call.
    void process(const Pattern* pattern, double anchor, const Transport& transport, int samples, juce::MidiBuffer& midi,
                 DrumSink* sink) noexcept;

    void restart() noexcept { mode = Mode::Idle; } // the next free-running block starts at beat 0

    // Pattern beat at the next block's first sample, or -1 when stopped.
    double position() const noexcept;

private:
    enum class Mode { Idle, Free, Host };

    struct Sounding {
        bool on = false;
        double off = 0;     // beats to its note-off, from half a sample before the current block
        int startedAt = -1; // sample of its note-on, if in the current block
    };

    void endAll(juce::MidiBuffer& midi, int sampleOffset) noexcept;

    std::array<std::uint8_t, kDrumCount> keys{};
    std::array<Sounding, kDrumCount> sounding{};
    double rate = 0;
    Mode mode = Mode::Idle;
    double beat = 0;   // pattern position where the last block stopped, in [0, length)
    double lead = 0;   // beats from `beat` to the next block's first sample
    double length = 0; // of the pattern last played, in beats
    double anchor = 0; // of the last host-synced block
};

}
