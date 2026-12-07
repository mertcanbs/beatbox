#pragma once

#include "preview/preview_kit.h"
#include "processor/audition.h"
#include "processor/capture.h"
#include "processor/rt_handoff.h"
#include "processor/saved.h"
#include "processor/sequencer.h"
#include "processor/snapshot.h"
#include "worker/worker.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>

namespace beatbox {

class Engine;
class Profile;

// The one interface the UI talks to: record or import a take, change how it is arranged, read the result.
//
// Threads and ownership:
// - Message thread: the public methods. All return at once; none waits for the engine.
// - Audio thread: process(), called by Processor. Copies input into Capture, picks up the newest Snapshot through
//   RtHandoff, renders the audition, loops the Snapshot's pattern through Sequencer into the MIDI output and, while
//   the preview parameter is on, into the PreviewKit, which it adds to the output. Never allocates, locks, makes a
//   system call, frees memory or touches a shared_ptr's count, and never wakes the worker. The Snapshot pointer it
//   gets is valid for that block.
// - Worker thread: runs the engine, and is the only thread that writes `latest` and publishes to the audio thread. It
//   notices what the audio thread did (a take ending, dial automation) by polling every Worker::kPollInterval.
// - Host state: save() and restore() run on any thread but the audio thread. restore() only queues the saved session
//   (latest wins, ahead of a file import not yet started) and moves Empty or Ready to Analysing so nothing new starts;
//   the worker decodes the take, analyses it with the saved settings and looping, and publishes. Until then save()
//   returns the queued session, so a save straight after a restore loses nothing. A recording in progress carries
//   on and replaces the restored take when it ends.
// - No audio (no device, a stopped stream): a stop that the audio thread has not seen within kStallTimeout returns the
//   session to Empty or Ready; a take it had begun is collected when audio flows again.
// - `mutex` guards the fields under it between the message and worker threads; the audio thread never takes it.
// - Snapshots are immutable and shared. Whichever non-audio thread drops the last reference frees one.
// A change message (on the message thread) follows every state or snapshot change. inputLevel(), recordedSeconds() and
// playhead() are atomics, cheap to poll from a timer (a live waveform is inputLevel() polled over time).
class Session : public juce::ChangeBroadcaster {
public:
    enum class State { Empty, Recording, Analysing, Ready };

    static constexpr double kStallTimeout = 0.5; // s

    State state() const noexcept { return current.load(std::memory_order_acquire); }

    void startRecording();                   // from Empty or Ready, once prepared; otherwise ignored
    void stopRecording();                    // recording also stops by itself at Capture::kMaxSeconds
    void importFile(const juce::File& file); // from Empty or Ready; an unreadable file returns to where it was

    // Re-arrange the current take; rapid changes coalesce and the latest wins. A new take resets both.
    void setTempoShift(int shift);           // -1 half, 0 as found, +1 double
    void setVoiceDrum(int voice, Drum drum); // lane reassignment

    void auditionVoice(int voice); // plays that voice's exemplar sound from the take through the output

    // Looping plays the pattern as MIDI: free-running while the host transport is stopped, on the host's bars while it
    // runs. It turns on by itself when a new take becomes Ready.
    void setLooping(bool on) noexcept { looping.store(on, std::memory_order_relaxed); }
    bool isLooping() const noexcept { return looping.load(std::memory_order_relaxed); }
    double playhead() const noexcept { return playheadBeat.load(std::memory_order_relaxed); } // pattern beat, -1 off

    // The current pattern as a Standard MIDI File named like "Beatbox 92bpm.mid", in a fresh folder under the temporary
    // directory, for dragging out; exports older than an hour are deleted. A null File when there is no pattern or the
    // file cannot be written.
    juce::File exportMidiFile() const;

    std::shared_ptr<const Snapshot> snapshot() const;      // null until the first take is analysed
    float inputLevel() noexcept { return capture.peak(); } // peak input since the last call, linear
    double recordedSeconds() const noexcept { return capture.recordedSeconds(); }

private:
    friend class Processor;

    // The parameters: dial 0..1, preview on above 0.5, previewLevel 0..1 (gain is its square).
    Session(Engine engine, const std::atomic<float>& dial, const std::atomic<float>& preview,
            const std::atomic<float>& previewLevel);
    ~Session() override;

    SavedSession save() const;        // encodes the take on first save, then reuses it
    void restore(SavedSession saved); // a session without a take restores to Empty

    void prepare(double sampleRate);                       // audio thread stopped
    void setMonitoring(bool on) noexcept { monitor = on; } // before audio starts; off, the input is not passed through
    void process(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi, int inputChannels,
                 juce::AudioPlayHead* playHead) noexcept;

    struct Preview final : DrumSink {
        void hit(Drum drum, std::uint8_t velocity, int sampleOffset) noexcept override {
            kit.noteOn(drum, velocity, sampleOffset);
        }
        PreviewKit kit;
        int tail = 0; // samples still to render after preview was switched off
        int tailLength = 0;
    };

    bool work(); // worker thread; true to keep polling
    void analyse(std::shared_ptr<const Take> take, std::optional<HostTiming> host, ArrangeSettings fresh = {},
                 bool loop = true);
    void apply(const std::shared_ptr<const SavedSession>& saved);
    void arrange(std::shared_ptr<const Take> take, std::shared_ptr<const Analysis> analysis,
                 std::optional<HostTiming> host);
    void setState(State next);
    State restingState() const noexcept { return latest ? State::Ready : State::Empty; } // worker thread

    std::unique_ptr<const Engine> engine;
    const std::atomic<float>& dial; // parameters, written by the host or the UI
    const std::atomic<float>& previewOn;
    const std::atomic<float>& previewLevel;
    juce::AudioFormatManager formats; // worker thread
    std::atomic<State> current{State::Empty};
    std::atomic<int> auditionRequest{-1};
    std::atomic<bool> looping{false};
    std::atomic<double> playheadBeat{-1};
    std::atomic<std::uint32_t> blocks{0}; // audio blocks processed, for the worker to see audio flowing
    bool monitor = true;
    Capture capture;
    Audition audition;                        // audio thread
    Sequencer sequencer;                      // audio thread
    Preview preview;                          // audio thread
    const Analysis* playedAnalysis = nullptr; // audio thread: of the live snapshot, to tell a new take from a change
    RtHandoff<Snapshot> toAudio;

    mutable std::mutex mutex;
    ArrangeSettings settings; // its dial is unused: arrange() reads `dial`
    bool settingsChanged = false;
    std::optional<juce::File> pendingFile;
    std::shared_ptr<const SavedSession> pendingRestore; // until the worker has published it
    mutable std::weak_ptr<const Take> storedFor;        // the take `stored` encodes
    mutable std::shared_ptr<const StoredTake> stored;
    std::shared_ptr<const Profile> profile;
    std::shared_ptr<const Snapshot> latest; // written under `mutex` by the worker only, so the worker reads it freely

    float arrangedDial = 0;       // worker thread
    std::uint32_t seenBlocks = 0; // worker thread
    double blocksSeenAt = 0;      // worker thread, Time::getMillisecondCounterHiRes
    std::uint64_t revision = 0;   // worker thread

    Worker worker; // last: its thread stops before anything above is destroyed
};

}
