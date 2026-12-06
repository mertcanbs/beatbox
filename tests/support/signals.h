#pragma once

#include <beatbox/types.h>

#include <cstdint>
#include <span>
#include <vector>

// Synthetic, vocal-like test signals. Deterministic: same arguments, same samples. Every sound is mono, peak-normalised
// to 1, and starts sounding at its first sample, so its onset is exactly where it is placed.
namespace beatbox::test {

// Seeded uniform noise in [-1, 1), identical on every platform.
class Noise {
public:
    explicit Noise(std::uint64_t seed) : state(seed) {}
    float next() noexcept;
    double gaussian() noexcept; // standard normal, for timing jitter

private:
    std::uint64_t state;
};

// "bom", "dum": sine gliding from 140 Hz down to 60 Hz, 3 ms attack, exponential decay. Dark and tonal; nearly all
// energy below 200 Hz.
std::vector<float> thump(double seconds = 0.15, double rate = kAnalysisRate);

// "ts", "psh", "k": white noise band-passed one octave wide around centreHz, 1 ms attack, exponential decay. Bright
// and noisy. Short and high (0.02 s, 8 kHz) makes a hat-like tick.
std::vector<float> noiseBurst(double centreHz = 5000, double seconds = 0.08, std::uint64_t seed = 1,
                              double rate = kAnalysisRate);

// "aa": harmonic tone at exactly pitchHz with /a/ formants (700, 1220, 2600 Hz), 10 ms attack, steady, 30 ms release.
// Voiced with a stable pitch.
std::vector<float> vowel(double pitchHz = 200, double seconds = 0.25, double rate = kAnalysisRate);

// "trrr": a vowel at pitchHz, amplitude-modulated at rateHz. Pulse k spans [k, k + 1) / rateHz and peaks in its middle;
// between pulses the level drops by `depth` (1 = silence). floor(seconds * rateHz) whole pulses.
std::vector<float> trill(double rateHz = 25, double seconds = 0.3, double pitchHz = 150, float depth = 0.95f,
                         double rate = kAnalysisRate);

// Start times of the pulses of trill(rateHz, seconds, ...), relative to the sound's start.
std::vector<double> trillPulseTimes(double rateHz, double seconds);

// Places sounds in a take over an optional noise floor.
class TakeBuilder {
public:
    explicit TakeBuilder(double lengthSeconds, double sampleRate = kAnalysisRate)
        : seconds(lengthSeconds), rate(sampleRate) {}

    // White noise at db RMS (dBFS) under the whole take.
    TakeBuilder& noiseFloor(float db, std::uint64_t seed = 7);
    // Mixes sound in starting at `at` seconds (nearest sample), scaled by gainDb. Truncated at the take's end.
    TakeBuilder& add(double at, std::span<const float> sound, float gainDb = 0);

    const std::vector<double>& onsets() const noexcept { return placed; } // every `at`, in call order
    std::vector<float> samples() const;
    Take take() const { return {samples(), rate}; }

private:
    struct Event {
        size_t start;
        std::vector<float> sound;
        float gain;
    };

    double seconds;
    double rate;
    float floorDb = -200;
    std::uint64_t floorSeed = 7;
    std::vector<Event> events;
    std::vector<double> placed;
};

// Gestures at the given onsets, for stages that start from gestures (rhythm, arranger).
std::vector<Gesture> gesturesAt(std::span<const double> onsets, double length = 0.1, float loudness = 1);

}
