#include "dsp/resample.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace beatbox {

namespace {

constexpr int kZeroCrossings = 24; // per side, at the cutoff frequency
constexpr int kPhases = 256;       // kernel table resolution; adjacent phases are interpolated linearly
constexpr double kBeta = 8.5;      // Kaiser window, about 85 dB stopband
constexpr double kCutoff = 0.92;   // of the lower Nyquist, centre of the transition band

double besselI0(double x) {
    double sum = 1, term = 1;
    const double q = x * x / 4;
    for (int k = 1; k < 64 && term > 1e-12 * sum; ++k) {
        term *= q / (static_cast<double>(k) * k);
        sum += term;
    }
    return sum;
}

}

std::vector<float> resample(std::span<const float> in, double fromRate, double toRate) {
    if (in.empty() || fromRate <= 0 || toRate <= 0)
        return {};
    if (fromRate == toRate)
        return {in.begin(), in.end()};

    const double ratio = toRate / fromRate;
    const double fc = kCutoff * std::min(1.0, ratio); // cutoff as a fraction of the input Nyquist
    const int half = static_cast<int>(std::ceil(kZeroCrossings / fc));
    const int taps = 2 * half;

    // Row p holds the kernel for fractional position p / kPhases: tap j weighs input sample floor(x) - half + 1 + j.
    std::vector<float> bank(static_cast<size_t>(kPhases + 1) * static_cast<size_t>(taps));
    const double i0Beta = besselI0(kBeta);
    for (int p = 0; p <= kPhases; ++p) {
        float* row = bank.data() + static_cast<size_t>(p) * static_cast<size_t>(taps);
        double sum = 0;
        for (int j = 0; j < taps; ++j) {
            const double t = static_cast<double>(p) / kPhases + half - 1 - j;
            const double u = t / half;
            const double window = std::abs(u) < 1 ? besselI0(kBeta * std::sqrt(1 - u * u)) / i0Beta : 0;
            const double x = std::numbers::pi * fc * t;
            const double h = (x == 0 ? 1 : std::sin(x) / x) * window;
            row[j] = static_cast<float>(h);
            sum += h;
        }
        const auto norm = static_cast<float>(1 / sum); // unity DC gain at every phase
        for (int j = 0; j < taps; ++j)
            row[j] *= norm;
    }

    const auto n = static_cast<std::ptrdiff_t>(in.size());
    const auto outSize = static_cast<size_t>(std::llround(static_cast<double>(n) * ratio));
    std::vector<float> out(outSize);
    const double step = fromRate / toRate;
    const float* src = in.data();
    for (size_t k = 0; k < outSize; ++k) {
        const double x = static_cast<double>(k) * step;
        const double xi = std::floor(x);
        const double p = (x - xi) * kPhases;
        const int p0 = std::min(static_cast<int>(p), kPhases - 1);
        const auto a = static_cast<float>(p - p0);
        const float* b0 = bank.data() + static_cast<size_t>(p0) * static_cast<size_t>(taps);
        const float* b1 = b0 + taps;
        const auto i0 = static_cast<std::ptrdiff_t>(xi) - half + 1;
        float s0 = 0, s1 = 0;
        if (i0 >= 0 && i0 + taps <= n) {
            const float* s = src + i0;
            for (int j = 0; j < taps; ++j) {
                s0 += s[j] * b0[j];
                s1 += s[j] * b1[j];
            }
        } else {
            const int from = static_cast<int>(std::max<std::ptrdiff_t>(0, -i0));
            const int to = static_cast<int>(std::min<std::ptrdiff_t>(taps, n - i0));
            for (int j = from; j < to; ++j) {
                s0 += src[i0 + j] * b0[j];
                s1 += src[i0 + j] * b1[j];
            }
        }
        out[k] = s0 + a * (s1 - s0);
    }
    return out;
}

}
