#include "support/signals.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace beatbox::test {

namespace {

constexpr double kTwoPi = 2 * std::numbers::pi;

size_t lengthOf(double seconds, double rate) { return static_cast<size_t>(std::llround(seconds * rate)); }

// Linear attack, exponential decay with time constant tau, 5 ms linear fade at the end so nothing clicks.
void shape(std::vector<float>& x, double rate, double attack, double tau) {
    const double fade = std::min(0.005 * rate, static_cast<double>(x.size()) / 2);
    const double n = static_cast<double>(x.size());
    for (size_t i = 0; i < x.size(); ++i) {
        const double t = static_cast<double>(i) / rate;
        double g = t < attack ? t / attack : std::exp(-(t - attack) / tau);
        g *= std::min(1.0, (n - static_cast<double>(i)) / fade);
        x[i] = static_cast<float>(x[i] * g);
    }
}

void normalise(std::vector<float>& x) {
    float peak = 0;
    for (const float v : x)
        peak = std::max(peak, std::abs(v));
    if (peak > 0)
        for (float& v : x)
            v /= peak;
}

// RBJ band-pass, 0 dB peak gain.
void bandPass(std::vector<float>& x, double centreHz, double q, double rate) {
    const double w = kTwoPi * centreHz / rate;
    const double alpha = std::sin(w) / (2 * q);
    const double a0 = 1 + alpha;
    const double b0 = alpha / a0, b2 = -alpha / a0, a1 = -2 * std::cos(w) / a0, a2 = (1 - alpha) / a0;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (float& v : x) {
        const double y = b0 * v + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1;
        x1 = v;
        y2 = y1;
        y1 = y;
        v = static_cast<float>(y);
    }
}

// Sum of harmonics of pitchHz under an /a/ formant envelope with a glottal tilt.
std::vector<float> harmonicTone(double pitchHz, size_t n, double rate) {
    constexpr double formants[3][3] = {{700, 130, 1.0}, {1220, 70, 0.5}, {2600, 160, 0.25}}; // Hz, width, gain
    std::vector<double> sum(n, 0.0);
    const double top = std::min(5000.0, rate / 2 * 0.9);
    for (int h = 1; h * pitchHz < top; ++h) {
        const double f = h * pitchHz;
        double envelope = 0.3;
        for (const auto& fm : formants)
            envelope += fm[2] / std::sqrt(1 + ((f - fm[0]) / fm[1]) * ((f - fm[0]) / fm[1]));
        const double amp = envelope / h;
        const double step = kTwoPi * f / rate;
        for (size_t i = 0; i < n; ++i)
            sum[i] += amp * std::sin(step * static_cast<double>(i));
    }
    std::vector<float> x(n);
    for (size_t i = 0; i < n; ++i)
        x[i] = static_cast<float>(sum[i]);
    return x;
}

}

float Noise::next() noexcept {
    // splitmix64
    std::uint64_t z = (state += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    z ^= z >> 31;
    return static_cast<float>(z >> 40) * (2.0f / 16777216.0f) - 1.0f;
}

double Noise::gaussian() noexcept {
    // Box-Muller on two uniforms in (0, 1].
    const double u1 = (static_cast<double>(next()) + 1.0) / 2.0 + 0x1p-26;
    const double u2 = (static_cast<double>(next()) + 1.0) / 2.0;
    return std::sqrt(-2 * std::log(std::min(u1, 1.0))) * std::cos(kTwoPi * u2);
}

std::vector<float> thump(double seconds, double rate) {
    std::vector<float> x(lengthOf(seconds, rate));
    double phase = 0;
    for (size_t i = 0; i < x.size(); ++i) {
        const double t = static_cast<double>(i) / rate;
        x[i] = static_cast<float>(std::sin(phase));
        phase += kTwoPi * (60 + 80 * std::exp(-t / 0.03)) / rate;
    }
    shape(x, rate, 0.003, seconds / 5);
    normalise(x);
    return x;
}

std::vector<float> noiseBurst(double centreHz, double seconds, std::uint64_t seed, double rate) {
    std::vector<float> x(lengthOf(seconds, rate));
    Noise noise(seed);
    for (float& v : x)
        v = noise.next();
    bandPass(x, centreHz, std::numbers::sqrt2, rate);
    bandPass(x, centreHz, std::numbers::sqrt2, rate);
    shape(x, rate, 0.001, seconds / 4);
    normalise(x);
    return x;
}

std::vector<float> vowel(double pitchHz, double seconds, double rate) {
    std::vector<float> x = harmonicTone(pitchHz, lengthOf(seconds, rate), rate);
    const double attack = 0.01, release = 0.03;
    const double n = static_cast<double>(x.size());
    for (size_t i = 0; i < x.size(); ++i) {
        const double t = static_cast<double>(i) / rate;
        const double left = (n - static_cast<double>(i)) / rate;
        x[i] = static_cast<float>(x[i] * std::min({1.0, t / attack, left / release}));
    }
    normalise(x);
    return x;
}

std::vector<float> trill(double rateHz, double seconds, double pitchHz, float depth, double rate) {
    const double pulses = std::floor(seconds * rateHz);
    std::vector<float> x = harmonicTone(pitchHz, lengthOf(pulses / rateHz, rate), rate);
    for (size_t i = 0; i < x.size(); ++i) {
        const double s = std::sin(std::numbers::pi * rateHz * static_cast<double>(i) / rate);
        x[i] = static_cast<float>(x[i] * ((1 - depth) + depth * s * s));
    }
    normalise(x);
    return x;
}

std::vector<double> trillPulseTimes(double rateHz, double seconds) {
    const auto count = static_cast<size_t>(std::floor(seconds * rateHz));
    std::vector<double> times(count);
    for (size_t k = 0; k < count; ++k)
        times[k] = static_cast<double>(k) / rateHz;
    return times;
}

TakeBuilder& TakeBuilder::noiseFloor(float db, std::uint64_t seed) {
    floorDb = db;
    floorSeed = seed;
    return *this;
}

TakeBuilder& TakeBuilder::add(double at, std::span<const float> sound, float gainDb) {
    events.push_back({lengthOf(at, rate), {sound.begin(), sound.end()}, std::pow(10.0f, gainDb / 20)});
    placed.push_back(at);
    return *this;
}

std::vector<float> TakeBuilder::samples() const {
    std::vector<float> x(lengthOf(seconds, rate), 0.0f);
    if (floorDb > -200) {
        // Uniform noise in [-1, 1) has RMS 1 / sqrt(3).
        const float scale = std::pow(10.0f, floorDb / 20) * std::numbers::sqrt3_v<float>;
        Noise noise(floorSeed);
        for (float& v : x)
            v = noise.next() * scale;
    }
    for (const Event& e : events)
        for (size_t i = 0; i < e.sound.size() && e.start + i < x.size(); ++i)
            x[e.start + i] += e.sound[i] * e.gain;
    return x;
}

std::vector<Gesture> gesturesAt(std::span<const double> onsets, double length, float loudness) {
    std::vector<Gesture> gestures;
    gestures.reserve(onsets.size());
    for (const double t : onsets)
        gestures.push_back({t, t + length, loudness, {}});
    return gestures;
}

}
