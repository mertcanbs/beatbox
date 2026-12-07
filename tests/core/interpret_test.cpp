#include "interpret/interpreter.h"
#include "support/signals.h"

#include <beatbox/engine.h>
#include <beatbox/profile.h>
#include <beatbox/stages.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <numbers>
#include <span>
#include <vector>

using namespace beatbox;

namespace {

using Formants = std::array<double, 3>;
constexpr Formants kA{700, 1220, 2600};
constexpr Formants kU{300, 870, 2240};

// Harmonic tone under a three-formant envelope, 10 ms attack, 30 ms release, peak 1.
std::vector<float> vowel(const Formants& formants, double pitchHz, double seconds) {
    const auto n = static_cast<size_t>(seconds * kAnalysisRate);
    std::vector<double> sum(n, 0.0);
    constexpr double widths[3] = {90, 110, 160}, gains[3] = {1.0, 0.5, 0.25};
    for (int h = 1; h * pitchHz < 5000; ++h) {
        const double f = h * pitchHz;
        double envelope = 0.05;
        for (size_t k = 0; k < 3; ++k) {
            const double x = (f - formants[k]) / widths[k];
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

// "ta", "tu": a bright click, then a vowel.
std::vector<float> syllable(const Formants& formants, double pitchHz, double seconds) {
    std::vector<float> x = test::noiseBurst(4500, 0.012);
    for (float& v : x)
        v *= 0.5f;
    const std::vector<float> v = vowel(formants, pitchHz, seconds);
    x.insert(x.end(), v.begin(), v.end());
    return x;
}

Descriptor describe(std::span<const float> sound) {
    const double seconds = static_cast<double>(sound.size()) / kAnalysisRate;
    const auto audio = test::TakeBuilder(seconds + 0.4).noiseFloor(-70).add(0.2, sound).samples();
    return makeDescriber()->describe(audio, {0.2, 0.2 + seconds, 1, {}});
}

constexpr double kBpm = 120;

// A hand-built analysis on a known grid (120 bpm, origin 0): voices are given, each sound described once.
class Built {
public:
    explicit Built(int bars) { analysis.grid = {kBpm, 0, bars, Feel::Straight, 0.5f, 1, false}; }

    // Returns the voice index.
    int voice(std::span<const float> sound, std::vector<double> beats) {
        const Descriptor d = describe(sound);
        const double seconds = static_cast<double>(sound.size()) / kAnalysisRate;
        for (const double b : beats)
            hits.push_back({b * 60 / kBpm, seconds, static_cast<int>(descriptors.size())});
        descriptors.push_back(d);
        return static_cast<int>(descriptors.size()) - 1;
    }

    const Analysis& done() {
        std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.onset < b.onset; });
        analysis.gestures.clear();
        analysis.descriptors.clear();
        analysis.voices.assign(descriptors.size(), {});
        for (const Hit& h : hits) {
            Voice& v = analysis.voices[static_cast<size_t>(h.voice)];
            v.gestures.push_back(static_cast<int>(analysis.gestures.size()));
            v.centroid = descriptors[static_cast<size_t>(h.voice)];
            v.exemplar = v.gestures.front();
            analysis.gestures.push_back({h.onset, h.onset + h.seconds, 1, {}});
            analysis.descriptors.push_back(descriptors[static_cast<size_t>(h.voice)]);
        }
        analysis.duration = analysis.grid.bars * 4 * 60 / kBpm;
        return analysis;
    }

private:
    struct Hit {
        double onset, seconds;
        int voice;
    };
    Analysis analysis;
    std::vector<Descriptor> descriptors;
    std::vector<Hit> hits;
};

std::vector<Drum> interpret(const Analysis& a, float dial = 0.5f, std::vector<std::optional<Drum>> overrides = {},
                            const Profile& profile = {}, const InterpreterConfig& config = {}) {
    ArrangeSettings settings;
    settings.dial = dial;
    settings.overrides = std::move(overrides);
    return makeInterpreter(config)->interpret(a, a.grid, settings, profile, *makeContextPrior());
}

std::vector<double> range(double from, double to, double step) {
    std::vector<double> x;
    for (double b = from; b < to - 1e-9; b += step)
        x.push_back(b);
    return x;
}

// Kick on 1 and 3, snare on 2 and 4, hats on the off-beat 8ths, over two bars.
struct Beat {
    Built built{2};
    int kick, snare, hat;
    Beat() {
        kick = built.voice(test::thump(0.15), {0, 2, 4, 6});
        snare = built.voice(test::noiseBurst(2500, 0.12), {1, 3, 5, 7});
        hat = built.voice(test::noiseBurst(9000, 0.02), range(0.5, 8, 1));
    }
};

}

TEST_CASE("a basic beat through the real stages is kick, snare and closed hat") {
    const auto kick = test::thump(0.15), snare = test::noiseBurst(2500, 0.12), hat = test::noiseBurst(9000, 0.02);
    test::TakeBuilder builder(4.4);
    builder.noiseFloor(-60);
    std::vector<std::pair<double, Drum>> expected;
    for (int bar = 0; bar < 2; ++bar)
        for (int beat = 0; beat < 4; ++beat) {
            const double t = 0.2 + (bar * 4 + beat) * 60 / kBpm;
            builder.add(t, beat % 2 ? snare : kick);
            expected.push_back({t, beat % 2 ? Drum::Snare : Drum::Kick});
            builder.add(t + 30 / kBpm, hat);
            expected.push_back({t + 30 / kBpm, Drum::ClosedHat});
        }
    const Engine engine;
    const Analysis analysis = engine.analyze(builder.take());
    REQUIRE(analysis.gestures.size() == expected.size());
    std::sort(expected.begin(), expected.end());

    for (const float dial : {0.0f, 0.5f, 1.0f}) {
        CAPTURE(dial);
        const auto drums = interpret(analysis, dial);
        REQUIRE(drums.size() == analysis.voices.size());
        for (size_t v = 0; v < analysis.voices.size(); ++v)
            for (int g : analysis.voices[v].gestures) {
                CAPTURE(analysis.gestures[static_cast<size_t>(g)].onset);
                CHECK(drums[v] == expected[static_cast<size_t>(g)].second);
            }
    }
}

TEST_CASE("a hand-built beat is kick, snare and closed hat at every dial") {
    Beat beat;
    const Analysis& a = beat.built.done();
    for (const float dial : {0.0f, 0.5f, 1.0f}) {
        CAPTURE(dial);
        const auto drums = interpret(a, dial);
        CHECK(drums[static_cast<size_t>(beat.kick)] == Drum::Kick);
        CHECK(drums[static_cast<size_t>(beat.snare)] == Drum::Snare);
        CHECK(drums[static_cast<size_t>(beat.hat)] == Drum::ClosedHat);
    }
}

TEST_CASE("syllables: boom is kick, ta is snare, ts is closed hat") {
    Built built(2);
    const int boom = built.voice(test::thump(0.25), {0, 2.5, 4, 6.5});
    const int ta = built.voice(syllable(kA, 180, 0.2), {1, 3, 5, 7});
    const int ts = built.voice(test::noiseBurst(7000, 0.06), {0.5, 1.5, 2, 3.5, 4.5, 5.5, 6, 7.5});
    const auto drums = interpret(built.done());
    CHECK(drums[static_cast<size_t>(boom)] == Drum::Kick);
    CHECK(drums[static_cast<size_t>(ta)] == Drum::Snare);
    CHECK(drums[static_cast<size_t>(ts)] == Drum::ClosedHat);
}

TEST_CASE("a closing run at falling pitch is toms, high to low") {
    Built built(2);
    const int kick = built.voice(test::thump(0.15), {0, 2, 4});
    const int snare = built.voice(syllable(kA, 180, 0.15), {1, 3, 5});
    const int high = built.voice(syllable(kU, 300, 0.15), {6, 6.5});
    const int mid = built.voice(syllable(kU, 220, 0.15), {7});
    const int low = built.voice(syllable(kU, 160, 0.15), {7.5});
    const auto drums = interpret(built.done());
    CHECK(drums[static_cast<size_t>(kick)] == Drum::Kick);
    CHECK(drums[static_cast<size_t>(snare)] == Drum::Snare);
    CHECK(drums[static_cast<size_t>(high)] == Drum::TomHigh);
    CHECK(drums[static_cast<size_t>(mid)] == Drum::TomMid);
    CHECK(drums[static_cast<size_t>(low)] == Drum::TomLow);
}

TEST_CASE("one voice on every beat is a sensible drum, never a crash") {
    const std::vector<std::vector<float>> sounds = {
        test::thump(0.15),      test::noiseBurst(2500, 0.12), test::noiseBurst(9000, 0.02),
        syllable(kA, 180, 0.2), syllable(kU, 200, 0.2),       test::noiseBurst(6000, 0.4)};
    for (size_t s = 0; s < sounds.size(); ++s) {
        CAPTURE(s);
        Built built(2);
        built.voice(sounds[s], range(0, 8, 1));
        const auto drums = interpret(built.done());
        REQUIRE(drums.size() == 1);
        CHECK(drums[0] != Drum::Crash);
        if (s == 0)
            CHECK(drums[0] == Drum::Kick);
    }
}

TEST_CASE("an over-split drum keeps one drum") {
    Built built(2);
    const int kickA = built.voice(test::thump(0.15), {0, 4});
    const int kickB = built.voice(test::thump(0.25), {2.5, 6.5});
    const int snareA = built.voice(syllable(kA, 180, 0.2), {1, 5});
    const int snareB = built.voice(syllable(kA, 150, 0.15), {3, 7});
    const int hat = built.voice(test::noiseBurst(9000, 0.02), range(0.5, 8, 1));
    const auto drums = interpret(built.done());
    CHECK(drums[static_cast<size_t>(kickA)] == Drum::Kick);
    CHECK(drums[static_cast<size_t>(kickB)] == Drum::Kick);
    CHECK(drums[static_cast<size_t>(snareA)] == Drum::Snare);
    CHECK(drums[static_cast<size_t>(snareB)] == Drum::Snare);
    CHECK(drums[static_cast<size_t>(hat)] == Drum::ClosedHat);
}

namespace {

// Flat over drums; one pair of drums strongly coexists.
class PairPrior final : public ContextPrior {
public:
    PairPrior(Drum x, Drum y) : a(x), b(y) {}
    float voiceScore(Drum, const VoiceContext&) const override { return -std::log(static_cast<float>(kDrumCount)); }
    float pairScore(Drum x, Drum y) const override { return (x == a && y == b) || (x == b && y == a) ? 6.0f : 0.0f; }

private:
    Drum a, b;
};

}

TEST_CASE("an override is kept and reaches other voices through pair scores") {
    Beat beat;
    const Analysis& a = beat.built.done();
    ArrangeSettings settings;
    const PairPrior prior(Drum::Crash, Drum::Rim);
    const auto interpreter = makeInterpreter();
    const auto before = interpreter->interpret(a, a.grid, settings, Profile{}, prior);
    CHECK(before[static_cast<size_t>(beat.kick)] == Drum::Kick);
    CHECK(before[static_cast<size_t>(beat.snare)] == Drum::Snare);

    settings.overrides.assign(static_cast<size_t>(beat.kick) + 1, std::nullopt);
    settings.overrides[static_cast<size_t>(beat.kick)] = Drum::Crash;
    const auto after = interpreter->interpret(a, a.grid, settings, Profile{}, prior);
    CHECK(after[static_cast<size_t>(beat.kick)] == Drum::Crash);
    CHECK(after[static_cast<size_t>(beat.snare)] == Drum::Rim);
    CHECK(after[static_cast<size_t>(beat.hat)] == Drum::ClosedHat);
}

TEST_CASE("an override against the sound is respected") {
    Beat beat;
    const Analysis& a = beat.built.done();
    std::vector<std::optional<Drum>> overrides(3);
    overrides[static_cast<size_t>(beat.hat)] = Drum::Kick;
    const auto drums = interpret(a, 0.5f, overrides);
    CHECK(drums[static_cast<size_t>(beat.hat)] == Drum::Kick);
    CHECK(drums[static_cast<size_t>(beat.kick)] == Drum::Kick);
}

TEST_CASE("a taught sound decides its voice; one quiet approval does not overrule clear sound") {
    Beat beat;
    const Analysis& a = beat.built.done();
    const Descriptor& snare = a.voices[static_cast<size_t>(beat.snare)].centroid;
    const Descriptor& kick = a.voices[static_cast<size_t>(beat.kick)].centroid;

    Profile taught;
    taught.learn(snare, Drum::Rim);
    CHECK(interpret(a, 0.5f, {}, taught)[static_cast<size_t>(beat.snare)] == Drum::Rim);

    Profile against;
    against.learn(kick, Drum::Snare);
    CHECK(interpret(a, 0.5f, {}, against)[static_cast<size_t>(beat.kick)] == Drum::Snare);

    Profile quiet;
    quiet.learn(kick, Drum::Snare, 0.25f);
    CHECK(interpret(a, 0.5f, {}, quiet)[static_cast<size_t>(beat.kick)] == Drum::Kick);
}

TEST_CASE("a voice without sound evidence follows its place in the bar") {
    InterpreterConfig config;
    for (auto& row : config.weights)
        row.fill(0);
    config.alike = 0; // the two voices are one sound
    for (const float dial : {0.0f, 1.0f}) {
        CAPTURE(dial);
        Built built(2);
        const int onBeats = built.voice(syllable(kA, 180, 0.2), {0, 2, 4, 6});
        const int backBeats = built.voice(syllable(kA, 180, 0.2), {1, 3, 5, 7});
        const auto drums = interpret(built.done(), dial, {}, {}, config);
        CHECK(drums[static_cast<size_t>(onBeats)] == Drum::Kick);
        CHECK(drums[static_cast<size_t>(backBeats)] == Drum::Snare);
    }
}

TEST_CASE("voice context counts steps over bars and wraps early hits") {
    Analysis a;
    for (const double t : {-0.01, 0.5, 2.25, 3.75, 3.9})
        a.gestures.push_back({t, t + 0.1, 1, {}});
    Voice v;
    v.gestures = {0, 1, 2, 3, 4};
    const Grid grid{120, 0, 2, Feel::Straight, 0.5f, 1, false};
    const VoiceContext c = voiceContext(a, v, grid);
    CHECK(c.steps[0] == 1); // -0.01 s rounds to step 0
    CHECK(c.steps[4] == 1);
    CHECK(c.steps[2] == 1); // 2.25 s: beat 4.5, step 2 of bar 2
    CHECK(c.steps[14] == 1);
    CHECK(c.steps[15] == 1);
    CHECK(c.hitsPerBar == Catch::Approx(2.5));
    float total = 0;
    for (float s : c.steps)
        total += s;
    CHECK(total == 5);
    CHECK(c.fillShare == Catch::Approx(2.0 / 5)); // 3.75 s and 3.9 s are in the last half bar

    // An onset a hair before the origin wraps to the end of the loop rather than being dropped.
    Analysis early;
    early.gestures.push_back({-0.07, 0, 1, {}});
    Voice one;
    one.gestures = {0};
    const VoiceContext w = voiceContext(early, one, grid);
    CHECK(w.steps[15] == 1);
    CHECK(w.fillShare == 1);
}

TEST_CASE("interpretation is deterministic and fast for eight voices") {
    Built built(2);
    built.voice(test::thump(0.15), {0, 4});
    built.voice(test::thump(0.25), {2.5, 6.5});
    built.voice(syllable(kA, 180, 0.2), {1, 5});
    built.voice(syllable(kA, 150, 0.15), {3, 7});
    built.voice(test::noiseBurst(9000, 0.02), range(0.5, 8, 1));
    built.voice(syllable(kU, 300, 0.15), {6});
    built.voice(syllable(kU, 220, 0.15), {6.75});
    built.voice(test::noiseBurst(5000, 0.5), {7.25});
    const Analysis& a = built.done();
    const auto first = interpret(a);
    REQUIRE(first.size() == 8);

    const auto interpreter = makeInterpreter();
    const auto prior = makeContextPrior();
    const ArrangeSettings settings;
    const Profile profile;
    constexpr int runs = 20;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < runs; ++i)
        CHECK(interpreter->interpret(a, a.grid, settings, profile, *prior) == first);
    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / runs;
    WARN("8 voices: " << ms << " ms");
}

TEST_CASE("no voices, no drums") {
    const Analysis a;
    CHECK(interpret(a).empty());
}
