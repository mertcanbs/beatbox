#include "dsp/db.h"
#include "dsp/fft.h"
#include "dsp/resample.h"
#include "dsp/spectrum.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <vector>

using namespace beatbox;

namespace {

std::vector<float> sine(double hz, double rate, size_t n, double phase = 0) {
    std::vector<float> x(n);
    for (size_t i = 0; i < n; ++i)
        x[i] = static_cast<float>(std::sin(2 * std::numbers::pi * hz * static_cast<double>(i) / rate + phase));
    return x;
}

float maxError(std::span<const float> a, std::span<const float> b) {
    float e = 0;
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i)
        e = std::max(e, std::abs(a[i] - b[i]));
    return e;
}

}

TEST_CASE("fft sizes") {
    CHECK(Fft::isValidSize(32));
    CHECK(Fft::isValidSize(1024));
    CHECK(Fft::isValidSize(960));
    CHECK_FALSE(Fft::isValidSize(16));
    CHECK_FALSE(Fft::isValidSize(1000));
    CHECK(Fft::nextValidSize(1) == 32);
    CHECK(Fft::nextValidSize(1024) == 1024);
    const int next = Fft::nextValidSize(1025);
    CHECK(next > 1024);
    CHECK(Fft::isValidSize(next));
}

TEST_CASE("fft puts a bin-centred sine in its bin") {
    const int n = 1024;
    Fft fft(n);
    CHECK(fft.size() == n);
    CHECK(fft.bins() == n / 2 + 1);
    const auto x = sine(10.0 * kAnalysisRate / n, kAnalysisRate, n);
    std::vector<float> mag(static_cast<size_t>(fft.bins()));
    fft.magnitudes(x, mag);
    CHECK(mag[10] == Catch::Approx(n / 2.0).epsilon(1e-4));
    for (size_t k = 0; k < mag.size(); ++k)
        if (k != 10)
            CHECK(mag[k] < 1e-2f);
}

TEST_CASE("fft reports DC and Nyquist") {
    const int n = 64;
    Fft fft(n);
    std::vector<float> x(n);
    for (int i = 0; i < n; ++i)
        x[static_cast<size_t>(i)] = 1.0f + (i % 2 == 0 ? 0.5f : -0.5f);
    std::vector<std::complex<float>> spectrum(static_cast<size_t>(fft.bins()));
    fft.forward(x, spectrum);
    CHECK(spectrum[0].real() == Catch::Approx(n));
    CHECK(spectrum[n / 2].real() == Catch::Approx(n / 2.0));
    CHECK(std::abs(spectrum[1]) < 1e-4f);
}

TEST_CASE("fft inverse undoes forward, aligned or not") {
    const int n = 480;
    Fft fft(n);
    std::vector<float> storage(n + 1);
    for (size_t i = 0; i < storage.size(); ++i)
        storage[i] =
            static_cast<float>(std::sin(0.37 * static_cast<double>(i)) + 0.1 * std::cos(2.1 * static_cast<double>(i)));
    for (size_t offset : {size_t{0}, size_t{1}}) {
        std::span<const float> x(storage.data() + offset, n);
        std::vector<std::complex<float>> spectrum(static_cast<size_t>(fft.bins()));
        std::vector<float> back(n);
        fft.forward(x, spectrum);
        fft.inverse(spectrum, back);
        CHECK(maxError(x, back) < 1e-5f);
    }
}

TEST_CASE("stft frames are centred on hops") {
    const int fftSize = 1024, hop = 256;
    const auto x = sine(1000, kAnalysisRate, 44100);
    const Spectrogram s = stft(x, fftSize, hop);
    CHECK(s.frames == 44100 / hop + 1);
    CHECK(s.bins == fftSize / 2 + 1);
    CHECK(s.mag.size() == static_cast<size_t>(s.frames * s.bins));
    const auto frame = s.frame(s.frames / 2);
    const auto peak = std::max_element(frame.begin(), frame.end()) - frame.begin();
    CHECK(peak == std::lround(1000.0 * fftSize / kAnalysisRate));
    // The first frame sees half a window of signal, the middle one a whole window.
    const float first = *std::max_element(s.frame(0).begin(), s.frame(0).end());
    const float middle = frame[static_cast<size_t>(peak)];
    CHECK(first < middle * 0.75f);
    CHECK(first > middle * 0.25f);
}

TEST_CASE("hann window") {
    const auto w = hann(8);
    CHECK(w[0] == 0.0f);
    CHECK(w[4] == Catch::Approx(1.0f));
    CHECK(w[2] == Catch::Approx(w[6]));
}

TEST_CASE("db helpers") {
    CHECK(ampToDb(1) == Catch::Approx(0));
    CHECK(ampToDb(0.1f) == Catch::Approx(-20));
    CHECK(powerToDb(0.01f) == Catch::Approx(-20));
    CHECK(dbToAmp(-6) == Catch::Approx(0.501187).epsilon(1e-4));
    CHECK(dbToPower(10) == Catch::Approx(10));
    CHECK(std::isfinite(ampToDb(0)));
    CHECK(ampToDb(0) >= kSilenceDb);
}

TEST_CASE("resample keeps an in-band sine") {
    for (const double from : {48000.0, 96000.0, 22050.0, 32000.0}) {
        const auto in = sine(1000, from, static_cast<size_t>(from));
        const auto out = resample(in, from, kAnalysisRate);
        REQUIRE(out.size() == 44100);
        const auto expected = sine(1000, kAnalysisRate, out.size());
        const std::span<const float> o(out), e(expected);
        // Away from the edges, where the input is cut off.
        CHECK(maxError(o.subspan(1000, 42000), e.subspan(1000, 42000)) < 2e-3f);
    }
}

TEST_CASE("resample removes what the new rate cannot hold") {
    const auto in = sine(23000, 48000, 48000);
    const auto out = resample(in, 48000, kAnalysisRate);
    float peak = 0;
    for (size_t i = 1000; i < out.size() - 1000; ++i)
        peak = std::max(peak, std::abs(out[i]));
    CHECK(peak < 1e-3f);
}

TEST_CASE("resample edge cases") {
    const std::vector<float> x{0.1f, 0.2f, 0.3f};
    CHECK(resample(x, kAnalysisRate) == x);
    CHECK(resample({}, 48000).empty());
    CHECK(resample(x, 0).empty());
    CHECK(resample(std::vector<float>(48000, 0.5f), 48000).size() == 44100);
    const auto dc = resample(std::vector<float>(4800, 0.5f), 48000);
    CHECK(dc[dc.size() / 2] == Catch::Approx(0.5f).epsilon(1e-4));
}
