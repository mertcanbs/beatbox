#pragma once

#include <beatbox/types.h>

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <mutex>
#include <optional>
#include <vector>

namespace beatbox {

struct Recorded {
    Take take;
    std::optional<HostTiming> host;
};

// Records the input, mixed to mono, into a buffer preallocated for kMaxSeconds at the host rate. process() runs on the
// audio thread and only copies samples; start() and stop() may be called from any thread; collect() runs on one
// non-audio thread; prepare() runs while the audio thread is stopped.
class Capture {
public:
    static constexpr double kMaxSeconds = 60;

    void prepare(double sampleRate);
    bool prepared() const noexcept { return rate.load(std::memory_order_relaxed) > 0; }

    void start() noexcept;
    void stop() noexcept;
    bool stopPending() const noexcept { return stopRequest.load(std::memory_order_relaxed); }
    // Gives up on a take whose audio stopped flowing: a start not yet seen is dropped; a take already begun ends at the
    // audio thread's next block, through the pending stop.
    void abandon() noexcept { startRequest.store(false, std::memory_order_relaxed); }

    void process(const float* const* input, int channels, int samples, juce::AudioPlayHead* playHead) noexcept;

    // The take finished since the last call (by stop(), reaching kMaxSeconds, or a rate change), if any. Its samples
    // may be empty when stop() came before the audio thread saw start().
    std::optional<Recorded> collect();

    double recordedSeconds() const noexcept; // of the current or last take
    float peak() noexcept;                   // peak input level since the last call, linear

private:
    void begin(juce::AudioPlayHead* playHead) noexcept;
    Recorded copyTake() const;

    std::mutex bufferMutex; // prepare() against collect(); never taken on the audio thread
    std::vector<float> buffer;
    std::atomic<double> rate{0};
    std::optional<Recorded> orphan; // a take cut short by a rate change, waiting for collect()

    std::atomic<bool> startRequest{false};
    std::atomic<bool> stopRequest{false};
    std::atomic<bool> done{false}; // set by the audio thread when a take ends; publishes length and host
    std::atomic<size_t> length{0};
    std::atomic<float> level{0};
    bool recording = false;         // audio thread
    std::optional<HostTiming> host; // written by the audio thread at a take's first sample
};

}
