#include "preview/preview_kit.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace beatbox {

namespace {

constexpr float kTwoPi = 6.28318531f;
constexpr float kSilent = 3e-5f;  // about -90 dB: components and voices below this stop
constexpr float kFlush = 1e-6f;   // decaying terms below this snap to zero, long before they could turn denormal
constexpr float kHeadroom = 0.6f; // a busy groove peaks a few dB under the output clipper's knee
constexpr std::int64_t kNever = std::numeric_limits<std::int64_t>::max();

struct HissPatch {
    float level = 0;
    float metal = 0; // share of the metallic oscillators against white noise
    float highpass = 20, lowpass = 20000, q = 0.707f;
    float attack = 0.0002f, decay = 0.01f; // s, time constants
    float bite = 0;                        // extra velocity exponent: clicks fade faster than bodies on soft hits
};

struct Patch {
    float body = 0;                           // tone level, 0 = none
    float pitch = 0;                          // Hz, where the tone settles
    float sweep = 0, sweepTime = 0.01f;       // extra pitch at the hit as a multiple of pitch, and its time constant
    float snap = 0, snapTime = 0.003f;        // a faster sweep on top, for the attack
    float ratio = 0, partial = 0;             // second mode: frequency ratio to the first, level
    float partialDecay = 0.01f, decay = 0.1f; // s, time constants
    float drive = 0;                          // tone saturation, 0 = clean
    float metalTune = 0;                      // metallic oscillator bank transposition, 0 = none
    HissPatch hiss[2];
    float darken = 0; // octaves the hiss lowpass drops from velocity 127 to 0
    float pan = 0;    // -1 left .. 1 right, drummer's perspective
    int group = -1;   // a hit damps earlier hits in its group
    float damp = 0.01f;
};

// Indexed by Drum.
constexpr Patch kPatches[kDrumCount] = {
    // Kick: a pitch-swept sine with a fast snap for the beater, saturated for punch on small speakers, plus a click.
    {.body = 0.55f,
     .pitch = 53,
     .sweep = 1.9f,
     .sweepTime = 0.04f,
     .snap = 4.5f,
     .snapTime = 0.0035f,
     .decay = 0.14f,
     .drive = 2.2f,
     .hiss = {HissPatch{.level = 0.2f, .highpass = 1500, .lowpass = 6000, .q = 0.8f, .decay = 0.005f, .bite = 1}},
     .darken = 1,
     .group = 0,
     .damp = 0.012f},
    // Snare: two drum-head modes and a stick crack over wide, darkening wire noise.
    {.body = 0.3f,
     .pitch = 182,
     .sweep = 0.3f,
     .sweepTime = 0.02f,
     .snap = 0.5f,
     .snapTime = 0.002f,
     .ratio = 1.62f,
     .partial = 0.45f,
     .partialDecay = 0.045f,
     .decay = 0.07f,
     .drive = 1.5f,
     .hiss = {HissPatch{
                  .level = 0.75f, .highpass = 1000, .lowpass = 8500, .q = 0.6f, .attack = 0.0005f, .decay = 0.17f},
              HissPatch{.level = 0.35f, .highpass = 2200, .lowpass = 5500, .q = 0.9f, .decay = 0.01f, .bite = 1}},
     .darken = 1.6f,
     .group = 1,
     .damp = 0.04f},
    // Rim (side stick): a short woody knock.
    {.body = 0.42f,
     .pitch = 520,
     .snap = 0.3f,
     .snapTime = 0.002f,
     .ratio = 3.4f,
     .partial = 1.0f,
     .partialDecay = 0.012f,
     .decay = 0.02f,
     .drive = 1.2f,
     .hiss = {HissPatch{.level = 0.55f, .highpass = 1600, .lowpass = 5000, .q = 1.3f, .decay = 0.007f}},
     .darken = 1,
     .pan = 0.05f},
    // Closed hat: inharmonic square-wave clang and noise, high-passed, short.
    {.metalTune = 1,
     .hiss = {HissPatch{.level = 1.2f,
                        .metal = 0.5f,
                        .highpass = 7200,
                        .lowpass = 16000,
                        .q = 0.7f,
                        .attack = 0.0003f,
                        .decay = 0.035f},
              HissPatch{.level = 0.36f, .highpass = 9000, .lowpass = 18000, .decay = 0.004f, .bite = 1}},
     .darken = 1.1f,
     .pan = -0.3f,
     .group = 2,
     .damp = 0.008f},
    // Open hat: the same metal, long, with a lower sizzle.
    {.metalTune = 1,
     .hiss = {HissPatch{.level = 0.66f,
                        .metal = 0.5f,
                        .highpass = 7000,
                        .lowpass = 16000,
                        .q = 0.7f,
                        .attack = 0.0005f,
                        .decay = 0.33f},
              HissPatch{.level = 0.2f,
                        .metal = 0.6f,
                        .highpass = 4200,
                        .lowpass = 9000,
                        .q = 0.8f,
                        .attack = 0.001f,
                        .decay = 0.2f}},
     .darken = 1.1f,
     .pan = -0.3f,
     .group = 2,
     .damp = 0.008f},
    // Toms: pitch-swept sines a fourth or so apart, an inharmonic membrane mode, stick and skin noise.
    {.body = 0.42f,
     .pitch = 196,
     .sweep = 0.45f,
     .sweepTime = 0.06f,
     .snap = 0.9f,
     .snapTime = 0.003f,
     .ratio = 1.59f,
     .partial = 0.25f,
     .partialDecay = 0.07f,
     .decay = 0.16f,
     .drive = 1.6f,
     .hiss = {HissPatch{.level = 0.12f, .highpass = 1200, .lowpass = 5000, .q = 0.8f, .decay = 0.007f, .bite = 1},
              HissPatch{.level = 0.06f, .highpass = 180, .lowpass = 1500, .q = 0.7f, .decay = 0.05f}},
     .darken = 1,
     .pan = -0.2f,
     .group = 3,
     .damp = 0.02f},
    {.body = 0.4f,
     .pitch = 139,
     .sweep = 0.45f,
     .sweepTime = 0.07f,
     .snap = 0.9f,
     .snapTime = 0.003f,
     .ratio = 1.59f,
     .partial = 0.25f,
     .partialDecay = 0.08f,
     .decay = 0.2f,
     .drive = 1.6f,
     .hiss = {HissPatch{.level = 0.12f, .highpass = 1100, .lowpass = 4500, .q = 0.8f, .decay = 0.007f, .bite = 1},
              HissPatch{.level = 0.06f, .highpass = 150, .lowpass = 1200, .q = 0.7f, .decay = 0.06f}},
     .darken = 1,
     .pan = 0.1f,
     .group = 4,
     .damp = 0.02f},
    {.body = 0.42f,
     .pitch = 94,
     .sweep = 0.45f,
     .sweepTime = 0.08f,
     .snap = 0.9f,
     .snapTime = 0.003f,
     .ratio = 1.59f,
     .partial = 0.25f,
     .partialDecay = 0.1f,
     .decay = 0.26f,
     .drive = 1.6f,
     .hiss = {HissPatch{.level = 0.12f, .highpass = 1000, .lowpass = 4000, .q = 0.8f, .decay = 0.007f, .bite = 1},
              HissPatch{.level = 0.06f, .highpass = 120, .lowpass = 1000, .q = 0.7f, .decay = 0.07f}},
     .darken = 1,
     .pan = 0.35f,
     .group = 5,
     .damp = 0.02f},
    // Crash: a bright, fast-fading wash over a darker one that rings on.
    {.metalTune = 1.47f,
     .hiss = {HissPatch{.level = 0.48f,
                        .metal = 0.3f,
                        .highpass = 5000,
                        .lowpass = 16000,
                        .q = 0.7f,
                        .attack = 0.001f,
                        .decay = 0.45f},
              HissPatch{.level = 0.25f,
                        .metal = 0.45f,
                        .highpass = 2600,
                        .lowpass = 9000,
                        .q = 0.8f,
                        .attack = 0.004f,
                        .decay = 1.1f}},
     .darken = 0.8f,
     .pan = -0.2f},
};

// TR-808 hat oscillators, Hz.
constexpr float kMetal[6] = {205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f};

float decayCoef(float seconds, double rate) noexcept {
    return static_cast<float>(std::exp(-1.0 / (static_cast<double>(seconds) * rate)));
}

// sin(2 pi phase) for phase in [0, 1), to about 1e-5.
inline float sine(float phase) noexcept {
    float x = kTwoPi * (phase < 0.5f ? phase : phase - 1.0f); // -pi..pi
    if (x > 1.57079633f)
        x = 3.14159265f - x;
    else if (x < -1.57079633f)
        x = -3.14159265f - x;
    const float x2 = x * x;
    return x * (1 + x2 * (-1.0f / 6 + x2 * (1.0f / 120 + x2 * (-1.0f / 5040 + x2 * (1.0f / 362880)))));
}

inline float softTanh(float x) noexcept {
    x = std::clamp(x, -3.0f, 3.0f);
    const float x2 = x * x;
    return x * (27 + x2) / (27 + 9 * x2);
}

// Identity up to the knee, then bends towards full scale without reaching it.
inline float softClip(float x) noexcept {
    constexpr float knee = 0.8f;
    const float a = std::abs(x);
    if (a <= knee)
        return x;
    const float u = std::min((a - knee) / (1 - knee), 1000.0f);
    return std::copysign(knee + (1 - knee) * u / (1 + u), x);
}

// Band-limits a naive square's step at phase t.
inline float polyBlep(float t, float dt) noexcept {
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1;
    }
    if (t > 1 - dt) {
        t = (t - 1) / dt;
        return t * t + t + t + 1;
    }
    return 0;
}

inline float flush(float x) noexcept { return x < kFlush ? 0.0f : x; }

}

void PreviewKit::Filter::set(float cutoff, float q, double sampleRate) noexcept {
    const double c = std::clamp(static_cast<double>(cutoff), 10.0, 0.45 * sampleRate);
    // Prewarped: the same response at any rate.
    const auto g = static_cast<float>(std::tan(3.14159265358979 * c / sampleRate));
    k = 1 / q;
    a1 = 1 / (1 + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;
    ic1 = ic2 = 0;
}

inline float PreviewKit::Filter::lowpass(float x) noexcept {
    const float v3 = x - ic2;
    const float v1 = a1 * ic1 + a2 * v3;
    const float v2 = ic2 + a2 * ic1 + a3 * v3;
    ic1 = 2 * v1 - ic1;
    ic2 = 2 * v2 - ic2;
    return v2;
}

inline float PreviewKit::Filter::highpass(float x) noexcept {
    const float v3 = x - ic2;
    const float v1 = a1 * ic1 + a2 * v3;
    const float v2 = ic2 + a2 * ic1 + a3 * v3;
    ic1 = 2 * v1 - ic1;
    ic2 = 2 * v2 - ic2;
    return x - k * v1 - v2;
}

void PreviewKit::prepare(double sampleRate) noexcept {
    rate = sampleRate;
    levelCoef = 1 - decayCoef(0.01f, rate);
    // White noise spreads its power over the whole band; keep the power inside any filter band the same at any rate.
    noiseScale = static_cast<float>(std::sqrt(rate / 44100.0));
    reset();
}

void PreviewKit::reset() noexcept {
    for (Voice& v : voices)
        v.active = false;
    clock = 0;
    seed = 0x9E3779B9u;
    level = levelTarget;
}

void PreviewKit::setLevel(float gain) noexcept { levelTarget = std::clamp(gain, 0.0f, 1.0f); }

int PreviewKit::activeVoices() const noexcept {
    return static_cast<int>(std::count_if(voices.begin(), voices.end(), [](const Voice& v) { return v.active; }));
}

float PreviewKit::random() noexcept {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return static_cast<float>(static_cast<std::int32_t>(seed)) * (1.0f / 2147483648.0f);
}

PreviewKit::Voice& PreviewKit::allocate() noexcept {
    Voice* quietest = &voices[0];
    float quietestPeak = std::numeric_limits<float>::max();
    for (Voice& v : voices) {
        if (!v.active)
            return v;
        const float peak = v.peak * v.chokeGain;
        if (v.start <= clock && peak < quietestPeak) {
            quietest = &v;
            quietestPeak = peak;
        }
    }
    return *quietest;
}

void PreviewKit::noteOn(Drum drum, int velocity, int sampleOffset) noexcept {
    const auto index = static_cast<int>(drum);
    if (rate <= 0 || index < 0 || index >= kDrumCount)
        return;
    const Patch& p = kPatches[index];
    const float v = static_cast<float>(std::clamp(velocity, 1, 127)) / 127;
    // About 30 dB from full to the softest ghost; each hit varies a little so rolls do not sound machine-made.
    const float gain = kHeadroom * std::pow(v, 1.35f) * (1 + 0.05f * random());
    const std::int64_t start = clock + std::max(sampleOffset, 0);
    const auto fs = static_cast<float>(rate);

    Voice& voice = allocate();
    voice = Voice{};
    voice.active = true;
    voice.start = start;
    voice.chokeAt = kNever;
    voice.group = p.group;
    voice.chokeCoef = decayCoef(p.damp, rate);
    voice.left = std::min(1.0f, 1 - p.pan);
    voice.right = std::min(1.0f, 1 + p.pan);
    random();
    voice.noise = seed | 1;

    if (p.body > 0) {
        voice.bodyGain = p.body * gain;
        voice.inc = p.pitch * (1 + 0.008f * random()) * (1 + 0.03f * (v - 0.75f)) / fs;
        voice.sweep = voice.snap = 1;
        voice.sweepAmount = p.sweep * (0.6f + 0.4f * v);
        voice.sweepCoef = decayCoef(p.sweepTime, rate);
        voice.snapAmount = p.snap * (0.4f + 0.6f * v);
        voice.snapCoef = decayCoef(p.snapTime, rate);
        voice.env = 1;
        voice.envCoef = decayCoef(p.decay * (1 + 0.04f * random()), rate);
        voice.ratio = p.ratio;
        voice.env2 = p.partial;
        voice.env2Coef = decayCoef(p.partialDecay, rate);
        voice.drive = p.drive;
        voice.driveNorm = p.drive > 0 ? 1 / softTanh(p.drive) : 1;
    }

    // Steepens the noise's top end, so high rates do not add ultrasonic energy that eats headroom.
    voice.air.set(18000, 0.707f, rate);
    const float bright = std::exp2((v - 1) * p.darken) * (1 + 0.05f * random());
    for (std::size_t k = 0; k < 2; ++k) {
        const HissPatch& h = p.hiss[k];
        if (h.level <= 0)
            continue;
        Hiss& s = voice.hiss[k];
        s.gain = h.level * gain * std::pow(v, h.bite);
        s.metal = h.metal;
        s.attack = 1;
        s.attackCoef = decayCoef(h.attack, rate);
        s.env = 1;
        s.envCoef = decayCoef(h.decay * (0.8f + 0.2f * v) * (1 + 0.04f * random()), rate);
        s.highpass.set(h.highpass, h.q, rate);
        s.lowpass.set(h.lowpass * bright, h.q, rate);
    }

    if (p.metalTune > 0) {
        voice.metal = true;
        const float tune = p.metalTune * (1 + 0.004f * random()) / fs;
        for (std::size_t k = 0; k < 6; ++k) {
            voice.metalInc[k] = kMetal[k] * tune;
            voice.metalPhase[k] = 0.5f + 0.5f * random();
        }
    }

    if (p.group < 0)
        return;
    // Order-independent: notes for one block may arrive in any order.
    for (Voice& other : voices) {
        if (&other == &voice || !other.active || other.group != p.group)
            continue;
        if (other.start < start)
            other.chokeAt = std::min(other.chokeAt, start);
        else if (other.start > start)
            voice.chokeAt = std::min(voice.chokeAt, other.start);
    }
}

void PreviewKit::renderVoice(Voice& v, int n) noexcept {
    const std::int64_t offset = v.start - clock;
    if (offset >= n)
        return;
    const int s = static_cast<int>(std::max<std::int64_t>(offset, 0));
    float* out = scratch.data();
    std::fill(out + s, out + n, 0.0f);

    if (v.bodyGain > 0) {
        float phase = v.phase, phase2 = v.phase2, sweep = v.sweep, snap = v.snap, env = v.env, env2 = v.env2;
        for (int i = s; i < n; ++i) {
            const float inc = v.inc * (1 + v.sweepAmount * sweep + v.snapAmount * snap);
            sweep *= v.sweepCoef;
            snap *= v.snapCoef;
            phase += inc;
            if (phase >= 1)
                phase -= 1;
            float x = sine(phase) * env;
            env *= v.envCoef;
            if (env2 > 0) {
                phase2 += inc * v.ratio;
                if (phase2 >= 1)
                    phase2 -= 1;
                x += sine(phase2) * env2;
                env2 *= v.env2Coef;
            }
            if (v.drive > 0)
                x = softTanh(x * v.drive) * v.driveNorm;
            out[i] += x * v.bodyGain;
        }
        v.phase = phase;
        v.phase2 = phase2;
        v.sweep = flush(sweep);
        v.snap = flush(snap);
        v.env = env;
        v.env2 = env2 * v.bodyGain < kSilent ? 0.0f : env2;
        if (env * v.bodyGain < kSilent && v.env2 <= 0)
            v.bodyGain = 0;
    }

    Hiss& h0 = v.hiss[0];
    Hiss& h1 = v.hiss[1];
    if (h0.gain > 0 || h1.gain > 0) {
        const bool on0 = h0.gain > 0, on1 = h1.gain > 0;
        const float whiteScale = noiseScale / 2147483648.0f;
        std::uint32_t noise = v.noise;
        for (int i = s; i < n; ++i) {
            noise ^= noise << 13;
            noise ^= noise >> 17;
            noise ^= noise << 5;
            const float white = static_cast<float>(static_cast<std::int32_t>(noise)) * whiteScale;
            float metal = 0;
            if (v.metal) {
                for (std::size_t k = 0; k < 6; ++k) {
                    const float dt = v.metalInc[k];
                    float t = v.metalPhase[k] + dt;
                    if (t >= 1)
                        t -= 1;
                    v.metalPhase[k] = t;
                    float t2 = t + 0.5f;
                    if (t2 >= 1)
                        t2 -= 1;
                    metal += (t < 0.5f ? 1.0f : -1.0f) + polyBlep(t, dt) - polyBlep(t2, dt);
                }
                metal *= 0.25f;
            }
            float y = 0;
            if (on0) {
                const float x = white + (metal - white) * h0.metal;
                y += h0.lowpass.lowpass(h0.highpass.highpass(x)) * h0.env * (1 - h0.attack) * h0.gain;
                h0.env *= h0.envCoef;
                h0.attack *= h0.attackCoef;
            }
            if (on1) {
                const float x = white + (metal - white) * h1.metal;
                y += h1.lowpass.lowpass(h1.highpass.highpass(x)) * h1.env * (1 - h1.attack) * h1.gain;
                h1.env *= h1.envCoef;
                h1.attack *= h1.attackCoef;
            }
            out[i] += v.air.lowpass(y);
        }
        v.noise = noise;
    }

    float peak = v.bodyGain * (v.env + v.env2);
    for (Hiss& h : v.hiss) {
        if (h.gain <= 0)
            continue;
        h.attack = flush(h.attack);
        if (h.gain * h.env < kSilent)
            h.gain = 0;
        else
            peak += h.gain * h.env;
    }

    int from = n;
    if (v.chokeAt != kNever && v.chokeAt - clock < n)
        from = std::max(s, static_cast<int>(std::max<std::int64_t>(v.chokeAt - clock, 0)));
    for (int i = s; i < from; ++i) {
        mixLeft[static_cast<std::size_t>(i)] += out[i] * v.left;
        mixRight[static_cast<std::size_t>(i)] += out[i] * v.right;
    }
    float g = v.chokeGain;
    for (int i = from; i < n; ++i) {
        g *= v.chokeCoef;
        mixLeft[static_cast<std::size_t>(i)] += out[i] * g * v.left;
        mixRight[static_cast<std::size_t>(i)] += out[i] * g * v.right;
    }
    v.chokeGain = g;
    v.peak = peak;
    if (peak * g < kSilent)
        v.active = false;
}

void PreviewKit::render(float* const* channels, int numChannels, int numSamples) noexcept {
    if (std::none_of(voices.begin(), voices.end(), [](const Voice& v) { return v.active; })) {
        clock += std::max(numSamples, 0);
        level = levelTarget;
        return;
    }
    for (int done = 0; done < numSamples;) {
        const int n = std::min(kChunk, numSamples - done);
        std::fill_n(mixLeft.begin(), n, 0.0f);
        std::fill_n(mixRight.begin(), n, 0.0f);
        for (Voice& v : voices)
            if (v.active)
                renderVoice(v, n);
        for (std::size_t i = 0; i < static_cast<std::size_t>(n); ++i) {
            level += (levelTarget - level) * levelCoef;
            mixLeft[i] = softClip(mixLeft[i]) * level;
            mixRight[i] = softClip(mixRight[i]) * level;
        }
        for (int c = 0; c < numChannels; ++c) {
            float* dest = channels[c] + done;
            if (c == 0 && numChannels > 1)
                for (int i = 0; i < n; ++i)
                    dest[i] += mixLeft[static_cast<std::size_t>(i)];
            else if (c == 1)
                for (int i = 0; i < n; ++i)
                    dest[i] += mixRight[static_cast<std::size_t>(i)];
            else
                for (int i = 0; i < n; ++i)
                    dest[i] += 0.5f * (mixLeft[static_cast<std::size_t>(i)] + mixRight[static_cast<std::size_t>(i)]);
        }
        clock += n;
        done += n;
    }
    if (std::abs(level - levelTarget) < 1e-6f)
        level = levelTarget;
}

}
