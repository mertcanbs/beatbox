#include "processor/capture.h"

#include <algorithm>
#include <cmath>

namespace beatbox {

void Capture::prepare(double sampleRate) {
    const std::lock_guard lock(bufferMutex);
    if (juce::exactlyEqual(sampleRate, rate.load(std::memory_order_relaxed)))
        return;
    // The buffer is about to change size: hand over a take in progress or not yet collected.
    if (recording || done.load(std::memory_order_acquire)) {
        orphan = copyTake();
        recording = false;
        done.store(false, std::memory_order_relaxed);
    }
    // Value-initialised: the pages are touched here, not on the audio thread.
    buffer = std::vector<float>(static_cast<size_t>(std::ceil(kMaxSeconds * sampleRate)));
    length.store(0, std::memory_order_relaxed);
    rate.store(sampleRate, std::memory_order_relaxed);
}

void Capture::start() noexcept {
    // A stop that has not been seen yet belongs to an earlier take.
    stopRequest.store(false, std::memory_order_relaxed);
    startRequest.store(true, std::memory_order_release);
}

void Capture::stop() noexcept { stopRequest.store(true, std::memory_order_release); }

void Capture::process(const float* const* input, int channels, int samples, juce::AudioPlayHead* playHead) noexcept {
    if (startRequest.exchange(false, std::memory_order_acquire))
        begin(playHead);
    if (stopRequest.exchange(false, std::memory_order_acquire) && recording) {
        recording = false;
        done.store(true, std::memory_order_release);
    }

    const auto n = static_cast<size_t>(std::max(samples, 0));
    const size_t at = length.load(std::memory_order_relaxed);
    float* dst = recording ? buffer.data() + at : nullptr;
    const size_t copy = recording ? std::min(n, buffer.size() - at) : 0;
    const float scale = channels > 0 ? 1.0f / static_cast<float>(channels) : 0.0f;
    float blockPeak = 0;
    for (size_t i = 0; i < n; ++i) {
        float sum = 0;
        for (int c = 0; c < channels; ++c)
            sum += input[c][i];
        const float mono = sum * scale;
        blockPeak = std::max(blockPeak, std::abs(mono));
        if (i < copy)
            dst[i] = mono;
    }

    if (recording) {
        length.store(at + copy, std::memory_order_relaxed);
        if (at + copy == buffer.size()) {
            recording = false;
            done.store(true, std::memory_order_release);
        }
    }

    float previous = level.load(std::memory_order_relaxed);
    while (blockPeak > previous && !level.compare_exchange_weak(previous, blockPeak, std::memory_order_relaxed)) {
    }
}

void Capture::begin(juce::AudioPlayHead* playHead) noexcept {
    host.reset();
    if (playHead != nullptr) {
        if (const auto position = playHead->getPosition(); position && position->getIsPlaying()) {
            const auto bpm = position->getBpm();
            const auto ppq = position->getPpqPosition();
            if (bpm && ppq && *bpm > 0)
                host = HostTiming{*bpm, *ppq};
        }
    }
    length.store(0, std::memory_order_relaxed);
    done.store(false, std::memory_order_relaxed);
    recording = !buffer.empty();
}

std::optional<Recorded> Capture::collect() {
    const std::lock_guard lock(bufferMutex);
    if (orphan)
        return std::exchange(orphan, std::nullopt);
    if (!done.load(std::memory_order_acquire))
        return std::nullopt;
    Recorded take = copyTake();
    done.store(false, std::memory_order_relaxed);
    return take;
}

Recorded Capture::copyTake() const {
    const auto n = std::min(length.load(std::memory_order_relaxed), buffer.size());
    return {
        Take{{buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(n)}, rate.load(std::memory_order_relaxed)},
        host};
}

double Capture::recordedSeconds() const noexcept {
    const double r = rate.load(std::memory_order_relaxed);
    return r > 0 ? static_cast<double>(length.load(std::memory_order_relaxed)) / r : 0;
}

float Capture::peak() noexcept { return level.exchange(0, std::memory_order_relaxed); }

}
