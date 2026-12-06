#include "describe/describer.h"
#include "support/signals.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <span>
#include <vector>

using namespace beatbox;

namespace {

constexpr double kAt = 0.2;

// Places the sound in a take over a -70 dB noise floor and describes it over its exact span.
Descriptor describe(std::span<const float> sound, float gainDb = 0, std::vector<double> pulses = {}) {
    const double seconds = static_cast<double>(sound.size()) / kAnalysisRate;
    const auto audio = test::TakeBuilder(kAt + seconds + 0.2).noiseFloor(-70).add(kAt, sound, gainDb).samples();
    for (double& p : pulses)
        p += kAt;
    return makeDescriber()->describe(audio, {kAt, kAt + seconds, 1, pulses});
}

std::vector<float> concat(std::vector<float> a, const std::vector<float>& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

float bandNorm(const Descriptor& d) {
    float sum = 0;
    for (const float b : d.bands)
        sum += b * b;
    return std::sqrt(sum);
}

void checkRanges(const Descriptor& d) {
    for (const float v : {d.brightness, d.attackBrightness, d.noisiness, d.voicing, d.lowEnergy}) {
        CHECK(v >= 0);
        CHECK(v <= 1);
    }
    for (const float b : d.bands)
        CHECK(b >= 0);
    CHECK(bandNorm(d) == Catch::Approx(1).margin(1e-4));
}

}

TEST_CASE("thump is dark, low and tonal") {
    const Descriptor d = describe(test::thump());
    checkRanges(d);
    CHECK(d.brightness < 0.15f);
    CHECK(d.attackBrightness < 0.25f);
    CHECK(d.lowEnergy > 0.9f);
    CHECK(d.noisiness < 0.3f);
    CHECK(d.voicing > 0.8f);
    CHECK(d.pitch > 55);
    CHECK(d.pitch < 145);
    CHECK(d.attack < 0.01f);
    CHECK(d.decay == Catch::Approx(0.069).margin(0.01)); // tau 0.03 s: -20 dB after 2.3 tau
    CHECK(d.duration == Catch::Approx(0.15).margin(1e-4));
}

TEST_CASE("noise burst is bright and noisy") {
    for (const double centre : {3000.0, 5000.0, 8000.0}) {
        const Descriptor d = describe(test::noiseBurst(centre, 0.08));
        checkRanges(d);
        CHECK(d.brightness > 0.7f);
        CHECK(d.attackBrightness > 0.7f);
        CHECK(d.noisiness > 0.5f);
        CHECK(d.voicing < 0.2f);
        CHECK(d.lowEnergy < 0.01f);
        CHECK(d.attack < 0.01f);
    }
    const Descriptor low = describe(test::noiseBurst(3000));
    const Descriptor high = describe(test::noiseBurst(8000));
    CHECK(low.brightness < high.brightness - 0.1f);
}

TEST_CASE("vowel is voiced with the right pitch") {
    for (const double hz : {65.0, 100.0, 150.0, 220.0, 330.0, 500.0, 750.0}) {
        CAPTURE(hz);
        const Descriptor d = describe(test::vowel(hz, 0.25));
        checkRanges(d);
        CHECK(d.voicing > 0.9f);
        CHECK(d.noisiness < 0.2f);
        CHECK(d.pitch == Catch::Approx(hz).epsilon(0.03));
        CHECK(d.brightness > 0.2f);
        CHECK(d.brightness < 0.6f);
    }
}

TEST_CASE("vowel is darker than noise, brighter than thump") {
    const Descriptor thump = describe(test::thump());
    const Descriptor vowel = describe(test::vowel());
    const Descriptor noise = describe(test::noiseBurst());
    CHECK(thump.brightness < vowel.brightness);
    CHECK(vowel.brightness < noise.brightness);
    CHECK(thump.lowEnergy > vowel.lowEnergy);
    CHECK(vowel.lowEnergy > noise.lowEnergy);
}

TEST_CASE("attack is described apart from the body") {
    // "ta": a bright noise click, then a vowel.
    const auto click = test::noiseBurst(5000, 0.012);
    const Descriptor ta = describe(concat(click, test::vowel(150, 0.2)));
    const Descriptor a = describe(test::vowel(150, 0.2));
    CHECK(ta.attackBrightness > 0.5f);
    CHECK(ta.attackBrightness > ta.brightness + 0.15f);
    CHECK(ta.brightness == Catch::Approx(a.brightness).margin(0.03));
    CHECK(ta.voicing > 0.9f);
    CHECK(ta.pitch == Catch::Approx(150).epsilon(0.03));

    // "da": a dark onset, same vowel.
    const Descriptor da = describe(concat(test::thump(0.012), test::vowel(150, 0.2)));
    CHECK(da.attackBrightness < ta.attackBrightness - 0.2f);
}

TEST_CASE("very short sounds are described whole") {
    const Descriptor tick = describe(test::noiseBurst(8000, 0.02));
    checkRanges(tick);
    CHECK(tick.brightness > 0.8f);
    CHECK(tick.attackBrightness > 0.8f);
    CHECK(tick.noisiness > 0.5f);
    CHECK(tick.duration == Catch::Approx(0.02).margin(1e-4));

    const Descriptor blip = describe(test::thump(0.03));
    checkRanges(blip);
    CHECK(blip.brightness < 0.2f);
    CHECK(blip.lowEnergy > 0.8f);
}

TEST_CASE("trill reports its rate") {
    for (const double rate : {15.0, 25.0, 32.0}) {
        CAPTURE(rate);
        const Descriptor d = describe(test::trill(rate, 0.3), 0, test::trillPulseTimes(rate, 0.3));
        CHECK(d.trillRate == Catch::Approx(rate).epsilon(0.01));
        CHECK(d.voicing > 0.5f);
    }
    CHECK(describe(test::vowel()).trillRate == 0);
    CHECK(describe(test::vowel(), 0, {0.0, 0.05}).trillRate == 0); // two pulses are a flam, not a trill
}

TEST_CASE("descriptor is loudness invariant") {
    const std::vector<std::vector<float>> sounds = {test::thump(), test::noiseBurst(), test::noiseBurst(8000, 0.02),
                                                    test::vowel(), test::vowel(90),    test::trill()};
    for (size_t i = 0; i < sounds.size(); ++i) {
        CAPTURE(i);
        const Descriptor a = describe(sounds[i]);
        const Descriptor b = describe(sounds[i], -20);
        CHECK(b.brightness == Catch::Approx(a.brightness).margin(0.02));
        CHECK(b.attackBrightness == Catch::Approx(a.attackBrightness).margin(0.02));
        CHECK(b.noisiness == Catch::Approx(a.noisiness).margin(0.02));
        CHECK(b.voicing == Catch::Approx(a.voicing).margin(0.02));
        CHECK(b.lowEnergy == Catch::Approx(a.lowEnergy).margin(0.02));
        CHECK(b.pitch == Catch::Approx(a.pitch).epsilon(0.01));
        for (size_t k = 0; k < a.bands.size(); ++k)
            CHECK(b.bands[k] == Catch::Approx(a.bands[k]).margin(0.03));
        CHECK(distance(a, b) < 0.05f);
    }
}

TEST_CASE("degenerate gestures") {
    const auto describer = makeDescriber();
    const std::vector<float> audio(4410, 0.0f);
    const Descriptor silent = describer->describe(audio, {0.01, 0.05, 1, {}});
    CHECK(silent.duration == Catch::Approx(0.04));
    CHECK(silent.brightness == 0);
    CHECK(silent.voicing == 0);
    CHECK(silent.pitch == 0);

    const Descriptor outside = describer->describe(audio, {0.5, 0.6, 1, {}});
    CHECK(outside.duration == Catch::Approx(0.1));
    CHECK(outside.brightness == 0);

    const Descriptor empty = describer->describe({}, {0, 0.1, 1, {}});
    CHECK(empty.bands[0] == 0);
}
