#include "prior/context_prior.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>

using namespace beatbox;

namespace {

// Hits at absolute 16th steps of a pattern `bars` long.
VoiceContext hitsAt(std::initializer_list<int> hits, int bars) {
    VoiceContext c;
    int late = 0;
    for (const int h : hits) {
        c.steps[static_cast<size_t>(h % kStepsPerBar)] += 1;
        late += h >= bars * kStepsPerBar - 8;
    }
    c.hitsPerBar = static_cast<float>(hits.size()) / static_cast<float>(bars);
    c.fillShare = static_cast<float>(late) / static_cast<float>(hits.size());
    return c;
}

Drum best(const ContextPrior& prior, const VoiceContext& c) {
    Drum top = Drum::Kick;
    for (int d = 1; d < kDrumCount; ++d)
        if (prior.voiceScore(static_cast<Drum>(d), c) > prior.voiceScore(top, c))
            top = static_cast<Drum>(d);
    return top;
}

}

TEST_CASE("prior places the backbeat", "[prior]") {
    const auto prior = makeContextPrior();
    CHECK(best(*prior, hitsAt({0, 8}, 1)) == Drum::Kick);
    CHECK(best(*prior, hitsAt({0, 8, 16, 24}, 2)) == Drum::Kick);
    CHECK(best(*prior, hitsAt({4, 12}, 1)) == Drum::Snare);
    CHECK(best(*prior, hitsAt({4, 12, 20, 28, 36, 44, 52, 60}, 4)) == Drum::Snare);
    CHECK(best(*prior, hitsAt({0, 2, 4, 6, 8, 10, 12, 14}, 1)) == Drum::ClosedHat);
    CHECK(best(*prior, hitsAt({0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30}, 2)) == Drum::ClosedHat);
}

TEST_CASE("prior hears a fill", "[prior]") {
    const auto prior = makeContextPrior();
    for (const int bars : {2, 4}) {
        const int end = bars * kStepsPerBar;
        const auto burst = hitsAt({end - 8, end - 7, end - 6, end - 5, end - 4, end - 3, end - 2, end - 1}, bars);
        float fill = prior->voiceScore(Drum::Snare, burst);
        for (const Drum tom : {Drum::TomHigh, Drum::TomMid, Drum::TomLow})
            fill = std::max(fill, prior->voiceScore(tom, burst));
        CHECK(fill > prior->voiceScore(Drum::Kick, burst));
    }
}

TEST_CASE("prior scores are finite posteriors", "[prior]") {
    const auto prior = makeContextPrior();
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    constexpr float inf = std::numeric_limits<float>::infinity();
    const float values[] = {0, 1, -1, 0.5f, 1e-30f, 1e30f, nan, inf, -inf};
    for (const float v : values)
        for (const float perBar : values)
            for (const float fill : values) {
                VoiceContext c;
                c.steps.fill(v);
                c.steps[3] = 1;
                c.hitsPerBar = perBar;
                c.fillShare = fill;
                float sum = 0;
                for (int d = 0; d < kDrumCount; ++d) {
                    const float s = prior->voiceScore(static_cast<Drum>(d), c);
                    REQUIRE(std::isfinite(s));
                    CHECK(s <= 0);
                    sum += std::exp(s);
                }
                CHECK_THAT(sum, Catch::Matchers::WithinAbs(1, 1e-4));
            }
    for (int d = 0; d < kDrumCount; ++d)
        CHECK(std::isfinite(prior->voiceScore(static_cast<Drum>(d), VoiceContext{})));
}

TEST_CASE("prior pair scores", "[prior]") {
    ContextPriorConfig config;
    config.sameDrumPair = -1.5f;
    const auto prior = makeContextPrior(config);
    for (int a = 0; a < kDrumCount; ++a)
        for (int b = 0; b < kDrumCount; ++b) {
            const float s = prior->pairScore(static_cast<Drum>(a), static_cast<Drum>(b));
            CHECK(std::isfinite(s));
            CHECK(s == prior->pairScore(static_cast<Drum>(b), static_cast<Drum>(a)));
            if (a == b)
                CHECK(s == -1.5f);
        }
    // Toms come together in fills.
    CHECK(prior->pairScore(Drum::TomHigh, Drum::TomLow) > prior->pairScore(Drum::TomHigh, Drum::ClosedHat));
}
