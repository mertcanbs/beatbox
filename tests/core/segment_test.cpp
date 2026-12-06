#include "support/signals.h"

#include "segment/segmenter.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace beatbox;

namespace {

constexpr double kOnsetTolerance = 0.01;

std::vector<Gesture> segment(const test::TakeBuilder& builder) { return makeSegmenter()->segment(builder.samples()); }

void checkOnsets(const std::vector<Gesture>& gestures, const std::vector<double>& expected) {
    REQUIRE(gestures.size() == expected.size());
    for (size_t i = 0; i < expected.size(); ++i) {
        INFO("gesture " << i);
        CHECK(std::abs(gestures[i].onset - expected[i]) < kOnsetTolerance);
    }
}

void checkWellFormed(const std::vector<Gesture>& gestures) {
    float loudest = 0;
    for (size_t i = 0; i < gestures.size(); ++i) {
        const Gesture& g = gestures[i];
        CHECK(g.end > g.onset);
        CHECK(g.loudness > 0);
        CHECK(g.loudness <= 1);
        loudest = std::max(loudest, g.loudness);
        if (i + 1 < gestures.size())
            CHECK(g.end <= gestures[i + 1].onset);
        CHECK(std::is_sorted(g.pulses.begin(), g.pulses.end()));
        for (const double p : g.pulses) {
            CHECK(p >= g.onset);
            CHECK(p < g.end);
        }
    }
    if (!gestures.empty())
        CHECK(loudest == 1.0f);
}

// "ta": a noise burst into a vowel.
std::vector<float> syllable(double vowelSeconds = 0.15) {
    const auto t = test::noiseBurst(4500, 0.04);
    const auto a = test::vowel(180, vowelSeconds);
    std::vector<float> x(static_cast<size_t>(0.015 * kAnalysisRate) + a.size(), 0.0f);
    for (size_t i = 0; i < t.size(); ++i)
        x[i] += t[i];
    for (size_t i = 0; i < a.size(); ++i)
        x[static_cast<size_t>(0.015 * kAnalysisRate) + i] += 0.7f * a[i];
    return x;
}

// Breath: soft noise with a slow 150 ms rise and a 100 ms fall.
std::vector<float> breath() {
    std::vector<float> x(static_cast<size_t>(0.25 * kAnalysisRate));
    test::Noise noise(3);
    for (size_t i = 0; i < x.size(); ++i) {
        const double t = static_cast<double>(i) / kAnalysisRate;
        x[i] = noise.next() * static_cast<float>(std::min(t / 0.15, (0.25 - t) / 0.1));
    }
    return x;
}

}

TEST_CASE("silence gives no gestures", "[segment]") {
    const auto segmenter = makeSegmenter();
    CHECK(segmenter->segment({}).empty());
    CHECK(segmenter->segment(std::vector<float>(10, 0.5f)).empty());
    CHECK(segmenter->segment(std::vector<float>(44100, 0.0f)).empty());
    CHECK(segment(test::TakeBuilder(2.0).noiseFloor(-70)).empty());
    CHECK(segment(test::TakeBuilder(2.0).noiseFloor(-35)).empty());
}

TEST_CASE("known sequence: exact count and onsets", "[segment]") {
    const auto bom = test::thump();
    const auto ts = test::noiseBurst(6000, 0.06);
    const auto tick = test::noiseBurst(8000, 0.02);
    const auto aa = test::vowel(220, 0.2);
    const auto ta = syllable();
    test::TakeBuilder builder(3.0);
    builder.noiseFloor(-60)
        .add(0.25, bom)
        .add(0.5, ts, -6)
        .add(0.75, bom, -3)
        .add(0.875, tick, -10)
        .add(1.0, ta)
        .add(1.25, ts, -6)
        .add(1.5, aa, -4)
        .add(1.875, tick, -14)
        .add(2.0, bom)
        .add(2.5, ta, -8);
    const auto gestures = segment(builder);
    checkOnsets(gestures, builder.onsets());
    checkWellFormed(gestures);
    for (const Gesture& g : gestures)
        CHECK(g.pulses.empty());
}

TEST_CASE("onsets at awkward times and levels", "[segment]") {
    const auto ta = syllable(0.08);
    test::TakeBuilder builder(2.0);
    builder.noiseFloor(-65);
    std::vector<double> expected;
    test::Noise jitter(11);
    double t = 0.1013;
    for (int i = 0; i < 9; ++i) {
        builder.add(t, ta, -static_cast<float>(i % 4) * 5);
        t += 0.17 + 0.02 * jitter.gaussian();
    }
    const auto gestures = segment(builder);
    checkOnsets(gestures, builder.onsets());
    checkWellFormed(gestures);
}

TEST_CASE("loudness is relative to the loudest gesture", "[segment]") {
    const auto ts = test::noiseBurst(5000, 0.08);
    test::TakeBuilder builder(1.5);
    builder.noiseFloor(-70).add(0.2, ts, -26).add(0.6, ts, -20).add(1.0, ts, -32);
    const auto gestures = segment(builder);
    REQUIRE(gestures.size() == 3);
    CHECK(gestures[0].loudness == Catch::Approx(0.5).margin(0.05));
    CHECK(gestures[1].loudness == 1.0f);
    CHECK(gestures[2].loudness == Catch::Approx(0.25).margin(0.03));
}

TEST_CASE("gesture ends where the energy has fallen or the next onset", "[segment]") {
    const auto ts = test::noiseBurst(5000, 0.12); // decays 30 dB in about 0.1 s
    const auto bom = test::thump(0.4);            // still about 20 dB up when the next sound starts
    test::TakeBuilder builder(2.0);
    builder.noiseFloor(-70).add(0.2, ts).add(0.6, bom).add(0.8, ts);
    const auto gestures = segment(builder);
    REQUIRE(gestures.size() == 3);
    CHECK(gestures[0].end == Catch::Approx(0.2 + 0.1).margin(0.015));
    CHECK(gestures[1].end <= gestures[2].onset);
    CHECK(gestures[1].end == gestures[2].onset);
    checkWellFormed(gestures);
}

TEST_CASE("steady background noise is ignored", "[segment]") {
    const auto bom = test::thump();
    const auto ts = test::noiseBurst(6000, 0.06);
    for (const float floorDb : {-50.0f, -40.0f, -30.0f}) {
        INFO("noise floor " << floorDb);
        test::TakeBuilder builder(2.5);
        builder.noiseFloor(floorDb, 5);
        for (int i = 0; i < 8; ++i)
            builder.add(0.2 + 0.25 * i, i % 2 ? ts : bom, i % 2 ? -6.0f : 0.0f);
        const auto gestures = segment(builder);
        checkOnsets(gestures, builder.onsets());
        checkWellFormed(gestures);
    }
}

TEST_CASE("clicks under the loudness floor and breaths are ignored", "[segment]") {
    const auto bom = test::thump();
    const auto click = test::noiseBurst(8000, 0.003);
    test::TakeBuilder builder(2.5);
    builder.noiseFloor(-70)
        .add(0.2, bom)
        .add(0.5, click, -40)
        .add(0.7, breath(), -20)
        .add(1.2, bom)
        .add(1.6, click, -36)
        .add(2.0, bom);
    checkOnsets(segment(builder), {0.2, 1.2, 2.0});
}

TEST_CASE("one syllable with several parts is one gesture", "[segment]") {
    // "tsack": noise burst, vowel, closing release burst while the vowel still sounds.
    const auto ts = test::noiseBurst(6000, 0.05);
    const auto aa = test::vowel(180, 0.22);
    const auto k = test::noiseBurst(2500, 0.03, 9);
    // "ta": burst into a vowel that starts as the burst dies away.
    const auto ta = syllable();
    test::TakeBuilder builder(3.0);
    builder.noiseFloor(-60);
    for (const double t : {0.2, 0.8, 1.4}) {
        builder.add(t, ts).add(t + 0.03, aa, -4).add(t + 0.18, k, -3);
    }
    builder.add(2.0, ta).add(2.5, ta, -6);
    const auto gestures = segment(builder);
    checkOnsets(gestures, {0.2, 0.8, 1.4, 2.0, 2.5});
    checkWellFormed(gestures);
    for (size_t i = 0; i < 3; ++i)
        CHECK(gestures[i].end > gestures[i].onset + 0.2);
}

TEST_CASE("a trill is one gesture with its pulses", "[segment]") {
    for (const double rate : {15.0, 25.0, 40.0}) {
        INFO("trill at " << rate << " Hz");
        const double seconds = 0.3;
        const auto trrr = test::trill(rate, seconds);
        const auto bom = test::thump();
        test::TakeBuilder builder(1.5);
        builder.noiseFloor(-60).add(0.2, bom).add(0.6, trrr).add(1.2, bom);
        const auto gestures = segment(builder);
        checkOnsets(gestures, builder.onsets());
        checkWellFormed(gestures);
        CHECK(gestures[0].pulses.empty());
        CHECK(gestures[2].pulses.empty());
        const auto expected = test::trillPulseTimes(rate, seconds);
        REQUIRE(gestures[1].pulses.size() == expected.size());
        for (size_t i = 0; i < expected.size(); ++i)
            CHECK(std::abs(gestures[1].pulses[i] - (0.6 + expected[i])) < 0.006);
    }
}

TEST_CASE("trrra: a trill running into a vowel is one gesture", "[segment]") {
    const double rate = 28;
    const auto trrr = test::trill(rate, 0.2, 160, 0.9f);
    const auto aa = test::vowel(160, 0.25);
    const double trillEnd = std::floor(0.2 * rate) / rate;
    test::TakeBuilder builder(1.5);
    builder.noiseFloor(-60).add(0.3, trrr).add(0.3 + trillEnd - 0.015, aa, -2);
    const auto gestures = segment(builder);
    REQUIRE(gestures.size() == 1);
    CHECK(std::abs(gestures[0].onset - 0.3) < kOnsetTolerance);
    CHECK(gestures[0].pulses.size() >= test::trillPulseTimes(rate, 0.2).size());
    CHECK(gestures[0].end > 0.3 + trillEnd + 0.2);
}

TEST_CASE("fast sixteenths stay separate", "[segment]") {
    const auto ta = syllable(0.05);
    const auto tick = test::noiseBurst(7000, 0.04);
    const auto bom = test::thump(0.09);
    for (const double step : {0.1, 0.11, 0.125}) {
        INFO("step " << step);
        test::TakeBuilder builder(2.0);
        builder.noiseFloor(-60);
        for (int i = 0; i < 12; ++i) {
            const auto& sound = i % 3 == 0 ? bom : i % 3 == 1 ? ta : tick;
            builder.add(0.2 + step * i, sound, i % 4 ? -6.0f : 0.0f);
        }
        const auto gestures = segment(builder);
        checkOnsets(gestures, builder.onsets());
        checkWellFormed(gestures);
        for (const Gesture& g : gestures)
            CHECK(g.pulses.empty());
    }
}

TEST_CASE("segmenting is deterministic", "[segment]") {
    test::TakeBuilder builder(1.0);
    builder.noiseFloor(-50).add(0.2, test::thump()).add(0.5, test::trill()).add(0.9, test::noiseBurst());
    const auto audio = builder.samples();
    const auto a = makeSegmenter()->segment(audio);
    const auto b = makeSegmenter()->segment(audio);
    REQUIRE(a.size() == b.size());
    for (size_t i = 0; i < a.size(); ++i) {
        CHECK(a[i].onset == b[i].onset);
        CHECK(a[i].end == b[i].end);
        CHECK(a[i].loudness == b[i].loudness);
        CHECK(a[i].pulses == b[i].pulses);
    }
}
