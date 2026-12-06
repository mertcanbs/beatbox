#include "support/signals.h"

#include "dsp/fft.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace beatbox;

namespace {

float peak(std::span<const float> x) {
    float p = 0;
    for (const float v : x)
        p = std::max(p, std::abs(v));
    return p;
}

// Power spectrum of the first 4096 samples (zero-padded).
std::vector<float> power(std::span<const float> x) {
    const int n = 4096;
    std::vector<float> frame(n, 0.0f);
    std::copy_n(x.begin(), std::min<size_t>(n, x.size()), frame.begin());
    Fft fft(n);
    std::vector<float> mag(static_cast<size_t>(fft.bins()));
    fft.magnitudes(frame, mag);
    for (float& m : mag)
        m *= m;
    return mag;
}

double hzOf(size_t bin) { return static_cast<double>(bin) * kAnalysisRate / 4096; }

double shareBelow(std::span<const float> p, double hz) {
    double below = 0, total = 0;
    for (size_t k = 0; k < p.size(); ++k) {
        total += p[k];
        if (hzOf(k) < hz)
            below += p[k];
    }
    return below / total;
}

double centroid(std::span<const float> p) {
    double num = 0, den = 0;
    for (size_t k = 0; k < p.size(); ++k) {
        num += hzOf(k) * p[k];
        den += p[k];
    }
    return num / den;
}

}

TEST_CASE("signals are deterministic and peak-normalised") {
    CHECK(test::noiseBurst(5000, 0.05, 3) == test::noiseBurst(5000, 0.05, 3));
    CHECK(test::noiseBurst(5000, 0.05, 3) != test::noiseBurst(5000, 0.05, 4));
    for (const auto& s : {test::thump(), test::noiseBurst(), test::vowel(), test::trill()})
        CHECK(peak(s) == Catch::Approx(1.0f));
    CHECK(test::thump(0.2).size() == 8820);
    CHECK(test::vowel(200, 0.1, 48000).size() == 4800);
}

TEST_CASE("noise is uniform and seeded") {
    test::Noise a(1), b(1);
    double sum = 0, sq = 0;
    for (int i = 0; i < 100000; ++i) {
        const float x = a.next();
        CHECK(x == b.next());
        REQUIRE(x >= -1.0f);
        REQUIRE(x < 1.0f);
        sum += x;
        sq += static_cast<double>(x) * x;
    }
    CHECK(sum / 100000 == Catch::Approx(0).margin(0.01));
    CHECK(sq / 100000 == Catch::Approx(1.0 / 3).epsilon(0.02));
}

TEST_CASE("thump is dark, noise burst is bright") {
    const auto thump = power(test::thump());
    CHECK(shareBelow(thump, 200) > 0.9);
    const auto burst = power(test::noiseBurst(6000));
    CHECK(shareBelow(burst, 1000) < 0.01);
    CHECK(centroid(burst) == Catch::Approx(6000).epsilon(0.2));
}

TEST_CASE("vowel has its pitch") {
    for (const double f0 : {110.0, 200.0, 330.0}) {
        const auto x = test::vowel(f0, 0.3);
        // Normalised autocorrelation of the steady middle: its first strong peak is at the period.
        const auto mid = std::span<const float>(x).subspan(2000, 8000);
        const int expected = static_cast<int>(std::lround(kAnalysisRate / f0));
        const auto r = [&mid](size_t lag) {
            double c = 0, e0 = 0, e1 = 0;
            for (size_t i = 0; i + lag < mid.size(); ++i) {
                c += static_cast<double>(mid[i]) * mid[i + lag];
                e0 += static_cast<double>(mid[i]) * mid[i];
                e1 += static_cast<double>(mid[i + lag]) * mid[i + lag];
            }
            return c / std::sqrt(e0 * e1);
        };
        int best = 0;
        double bestR = 0;
        for (size_t lag = 40; lag < 600 && best == 0; ++lag) {
            const double v = r(lag);
            if (v > 0.9 && v >= r(lag - 1) && v >= r(lag + 1)) {
                best = static_cast<int>(lag);
                bestR = v;
            }
        }
        CHECK(std::abs(best - expected) <= 1);
        CHECK(bestR > 0.95);
    }
}

TEST_CASE("trill pulses at its rate") {
    const double rate = 25, seconds = 0.3;
    const auto x = test::trill(rate, seconds);
    const auto pulses = test::trillPulseTimes(rate, seconds);
    REQUIRE(pulses.size() == 7);
    CHECK(x.size() == static_cast<size_t>(std::lround(7 / rate * kAnalysisRate)));
    // Loud in the middle of each pulse, quiet at its boundaries.
    const auto rms = [&x](double t) {
        const auto c = static_cast<size_t>(t * kAnalysisRate);
        double s = 0;
        for (size_t i = c - 50; i < c + 50; ++i)
            s += static_cast<double>(x[i]) * x[i];
        return std::sqrt(s / 100);
    };
    for (size_t k = 1; k < pulses.size(); ++k)
        CHECK(rms(pulses[k] + 0.5 / rate) > 10 * rms(pulses[k]));
}

TEST_CASE("take builder places sounds over a noise floor") {
    const auto burst = test::noiseBurst();
    test::TakeBuilder builder(1.0);
    builder.noiseFloor(-40).add(0.25, burst).add(0.6, burst, -6).add(0.99, burst);
    CHECK(builder.onsets() == std::vector<double>{0.25, 0.6, 0.99});
    const Take take = builder.take();
    CHECK(take.sampleRate == kAnalysisRate);
    REQUIRE(take.samples.size() == 44100);
    const std::span<const float> x(take.samples);
    double floor = 0;
    for (size_t i = 0; i < 10000; ++i)
        floor += static_cast<double>(x[i]) * x[i];
    CHECK(10 * std::log10(floor / 10000) == Catch::Approx(-40).margin(0.5));
    CHECK(peak(x.subspan(11025, 4000)) == Catch::Approx(1).margin(0.05));
    CHECK(peak(x.subspan(26460, 4000)) == Catch::Approx(0.5).margin(0.05));
    CHECK(builder.samples() == take.samples);
}

TEST_CASE("gestures at onsets") {
    const auto g = test::gesturesAt(std::vector<double>{0.1, 0.6}, 0.05, 0.5f);
    REQUIRE(g.size() == 2);
    CHECK(g[1].onset == 0.6);
    CHECK(g[1].end == Catch::Approx(0.65));
    CHECK(g[1].loudness == 0.5f);
    CHECK(g[1].pulses.empty());
}
