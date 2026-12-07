#pragma once

#include <beatbox/types.h>

#include <array>
#include <cstdint>

namespace beatbox {

// A small synthesised drum kit for hearing a pattern before it leaves the plugin. Everything is generated in code.
// prepare() runs with audio stopped; the rest is audio-thread safe: no allocation, locks or system calls, a fixed
// voice pool (when full, the quietest sounding voice is stolen) and no denormals. Sounds the same at any rate.
class PreviewKit {
public:
    static constexpr int kVoices = 32;

    void prepare(double sampleRate) noexcept; // also reset()s
    void reset() noexcept;                    // silences every voice and drops pending notes
    void setLevel(float gain) noexcept;       // linear output gain, clamped to 0..1, ramped; default 1

    // velocity 1..127. sampleOffset counts from the first sample of the next render() and may run past its end.
    // Hats choke earlier hats; kick, snare and each tom damp their own earlier hits.
    void noteOn(Drum drum, int velocity, int sampleOffset) noexcept;

    // Adds the kit into `channels`: left and right into the first two, the mono mix into a lone channel or any after
    // the second. Output peaks stay below full scale however dense the pattern.
    void render(float* const* channels, int numChannels, int numSamples) noexcept;

    int activeVoices() const noexcept; // sounding or pending

private:
    static constexpr int kChunk = 64;

    struct Filter { // topology-preserving state-variable filter (Simper)
        float a1 = 0, a2 = 0, a3 = 0, k = 0, ic1 = 0, ic2 = 0;
        void set(float cutoff, float q, double sampleRate) noexcept;
        float lowpass(float x) noexcept;
        float highpass(float x) noexcept;
    };
    struct Hiss {
        float gain = 0, metal = 0, attack = 0, attackCoef = 0, env = 0, envCoef = 0;
        Filter highpass, lowpass;
    };
    struct Voice {
        bool active = false;
        std::int64_t start = 0, chokeAt = 0; // kit clock, samples
        int group = -1;
        float chokeGain = 1, chokeCoef = 0, left = 0, right = 0, peak = 0;
        float bodyGain = 0, phase = 0, inc = 0, sweep = 0, sweepAmount = 0, sweepCoef = 0, snap = 0, snapAmount = 0,
              snapCoef = 0, env = 0, envCoef = 0;
        float phase2 = 0, ratio = 0, env2 = 0, env2Coef = 0, drive = 0, driveNorm = 1;
        std::array<Hiss, 2> hiss;
        Filter air;
        std::array<float, 6> metalPhase{}, metalInc{};
        bool metal = false;
        std::uint32_t noise = 1;
    };

    Voice& allocate() noexcept;
    void renderVoice(Voice& voice, int n) noexcept;
    float random() noexcept; // -1..1

    double rate = 0;
    std::int64_t clock = 0;
    std::uint32_t seed = 1;
    float level = 1, levelTarget = 1, levelCoef = 1, noiseScale = 1;
    std::array<Voice, kVoices> voices;
    std::array<float, kChunk> scratch{}, mixLeft{}, mixRight{};
};

}
