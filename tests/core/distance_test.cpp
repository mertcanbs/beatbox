#include "describe/describer.h"
#include "support/signals.h"

#include <beatbox/types.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <span>
#include <string>
#include <vector>

using namespace beatbox;

namespace {

Descriptor sound(float brightness, float noisiness) {
    Descriptor d;
    d.brightness = brightness;
    d.attackBrightness = brightness;
    d.noisiness = noisiness;
    d.bands.fill(0.25f);
    return d;
}

using Formants = std::array<double, 3>;
constexpr Formants kA{700, 1220, 2600};
constexpr Formants kU{300, 870, 2240};
constexpr Formants kI{280, 2250, 2900};

// Harmonic tone under a three-formant envelope, 10 ms attack, 30 ms release, peak 1.
std::vector<float> vowel(const Formants& formants, double pitchHz, double seconds) {
    const auto n = static_cast<size_t>(seconds * kAnalysisRate);
    std::vector<double> sum(n, 0.0);
    constexpr double widths[3] = {90, 110, 160}, gains[3] = {1.0, 0.5, 0.25};
    for (int h = 1; h * pitchHz < 5000; ++h) {
        const double f = h * pitchHz;
        double envelope = 0.05;
        for (int k = 0; k < 3; ++k) {
            const double x = (f - formants[static_cast<size_t>(k)]) / widths[k];
            envelope += gains[k] / std::sqrt(1 + x * x);
        }
        const double step = 2 * std::numbers::pi * f / kAnalysisRate;
        for (size_t i = 0; i < n; ++i)
            sum[i] += envelope / h * std::sin(step * static_cast<double>(i));
    }
    std::vector<float> x(n);
    double peak = 0;
    for (const double v : sum)
        peak = std::max(peak, std::abs(v));
    for (size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / kAnalysisRate, left = static_cast<double>(n - i) / kAnalysisRate;
        x[i] = static_cast<float>(sum[i] / peak * std::min({1.0, t / 0.01, left / 0.03}));
    }
    return x;
}

// A consonant then a vowel: "ta", "tu", "ti".
std::vector<float> syllable(const Formants& formants, double pitchHz, double seconds, std::uint64_t seed = 1) {
    std::vector<float> x = test::noiseBurst(4500, 0.012, seed);
    for (float& v : x)
        v *= 0.5f;
    const std::vector<float> v = vowel(formants, pitchHz, seconds);
    x.insert(x.end(), v.begin(), v.end());
    return x;
}

Descriptor describe(std::span<const float> sound, float gainDb = 0) {
    const double seconds = static_cast<double>(sound.size()) / kAnalysisRate;
    const auto audio = test::TakeBuilder(seconds + 0.4).noiseFloor(-70).add(0.2, sound, gainDb).samples();
    return makeDescriber()->describe(audio, {0.2, 0.2 + seconds, 1, {}});
}

// Families: sounds within one differ in vowel or noise colour only; across families they differ in kind.
enum class Family { Thump, Vowel, Noise };

struct Sound {
    std::string name;
    Family family;
    Descriptor a, b; // two renditions: level, pitch, length and noise differ a little
};

std::vector<Sound> sounds() {
    return {
        {"bom", Family::Thump, describe(test::thump(0.15)), describe(test::thump(0.18), -8)},
        {"ta", Family::Vowel, describe(syllable(kA, 120, 0.2)), describe(syllable(kA, 130, 0.17, 2), -10)},
        {"tu", Family::Vowel, describe(syllable(kU, 120, 0.2)), describe(syllable(kU, 112, 0.24, 3), -6)},
        {"ti", Family::Vowel, describe(syllable(kI, 120, 0.2)), describe(syllable(kI, 126, 0.18, 4), -12)},
        {"aa", Family::Vowel, describe(test::vowel(200, 0.25)), describe(test::vowel(212, 0.3), -6)},
        {"ts", Family::Noise, describe(test::noiseBurst(6000, 0.1)), describe(test::noiseBurst(6300, 0.12, 5), -10)},
        {"k", Family::Noise, describe(test::noiseBurst(2500, 0.03)), describe(test::noiseBurst(2450, 0.035, 6), -6)},
        {"tick", Family::Noise, describe(test::noiseBurst(9000, 0.02)), describe(test::noiseBurst(9500, 0.02, 7), -6)},
    };
}

float closest(const Sound& x, const Sound& y) {
    return std::min({distance(x.a, y.a), distance(x.a, y.b), distance(x.b, y.a), distance(x.b, y.b)});
}

}

TEST_CASE("distance basics") {
    const Descriptor dark = sound(0.2f, 0.1f);
    const Descriptor darkish = sound(0.25f, 0.1f);
    const Descriptor bright = sound(0.9f, 0.9f);

    CHECK(distance(dark, dark) == 0.0f);
    CHECK(distance(dark, bright) > 0.0f);
    CHECK(distance(dark, bright) == distance(bright, dark));
    CHECK(distance(dark, darkish) < distance(dark, bright));
}

TEST_CASE("distance ignores what does not define the sound") {
    Descriptor a = sound(0.3f, 0.2f), b = a;
    b.attack = 0.05f;
    b.decay = 0.3f;
    b.trillRate = 25;
    CHECK(distance(a, b) == 0.0f);
    a.pitch = 200;
    b.pitch = 0; // unvoiced
    CHECK(distance(a, b) == 0.0f);
}

// The scale Grouper and Profile rely on.
TEST_CASE("distance scale: renditions below 0.2, different sounds above 1") {
    const std::vector<Sound> all = sounds();
    for (const Sound& s : all) {
        CAPTURE(s.name);
        CHECK(distance(s.a, s.b) < 0.2f);
    }
    for (size_t i = 0; i < all.size(); ++i)
        for (size_t j = i + 1; j < all.size(); ++j) {
            const Sound &x = all[i], &y = all[j];
            CAPTURE(x.name, y.name);
            if (x.family != y.family)
                CHECK(closest(x, y) > 1.0f);
        }
}

// Within a family the scale is not reached yet: a vowel change alone gives about 0.5..1 (tuning, #19).
TEST_CASE("distance within a family: different vowels and noises stay apart") {
    const std::vector<Sound> all = sounds();
    const auto find = [&](const std::string& name) {
        return *std::find_if(all.begin(), all.end(), [&](const Sound& s) { return s.name == name; });
    };
    CHECK(closest(find("ta"), find("tu")) > 0.7f);
    CHECK(closest(find("ta"), find("ti")) > 0.7f);
    CHECK(closest(find("tu"), find("aa")) > 0.7f);
    CHECK(closest(find("ti"), find("aa")) > 0.7f);
    CHECK(closest(find("tu"), find("ti")) > 0.4f);
    CHECK(closest(find("ts"), find("k")) > 0.7f);
    CHECK(closest(find("ts"), find("tick")) > 0.5f);
    CHECK(closest(find("k"), find("tick")) > 1.0f);
    CHECK(closest(find("ta"), find("aa")) < 0.7f); // the same vowel, with and without a consonant
}

TEST_CASE("pitch and duration count lightly") {
    const Descriptor low = describe(syllable(kA, 110, 0.2));
    const Descriptor high = describe(syllable(kA, 150, 0.2));
    const Descriptor longer = describe(syllable(kA, 110, 0.35));
    const Descriptor tu = describe(syllable(kU, 110, 0.2));
    CHECK(distance(low, high) < 0.5f);
    CHECK(distance(low, longer) < 0.3f);
    CHECK(distance(low, high) < distance(low, tu) / 2);
    CHECK(distance(low, longer) < distance(low, tu) / 2);
}
