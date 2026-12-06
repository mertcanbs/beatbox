#include "describe/describer.h"

#include "dsp/fft.h"
#include "dsp/spectrum.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <numbers>
#include <vector>

namespace beatbox {

namespace {

using Bands = std::array<float, kBandCount>;

float clamp01(float x) { return std::clamp(x, 0.0f, 1.0f); }

float smoothstep(float lo, float hi, float x) {
    const float t = clamp01((x - lo) / (hi - lo));
    return t * t * (3 - 2 * t);
}

struct Band {
    int first = 0;
    std::vector<float> weights; // bins first .. first + size - 1
};

class SpectralDescriber final : public Describer {
public:
    explicit SpectralDescriber(const DescriberConfig& c) : config(c), window(hann(c.fftSize)) {
        const int bins = c.fftSize / 2 + 1;
        const double binHz = kAnalysisRate / c.fftSize;
        floorBin = std::max(1, static_cast<int>(std::ceil(c.floorHz / binHz)));

        // Soft split, linear in log-frequency across lowSplitOctaves, so a harmonic near the split does not jump.
        const double split = std::log2(c.lowSplitHz), half = c.lowSplitOctaves / 2;
        for (int k = floorBin; k < bins; ++k) {
            const double w = std::clamp((split + half - std::log2(k * binHz)) / (2 * half), 0.0, 1.0);
            if (w <= 0)
                break;
            lowWeights.push_back(static_cast<float>(w));
        }

        // Triangular bands, log-spaced centres; adjacent triangles sum to 1 between the first and last centre.
        const double ratio = std::pow(c.bandHighHz / c.bandLowHz, 1.0 / (kBandCount - 1));
        for (int b = 0; b < kBandCount; ++b) {
            const double centre = c.bandLowHz * std::pow(ratio, b);
            const double lo = std::log(centre / ratio), mid = std::log(centre), hi = std::log(centre * ratio);
            Band& band = bands[static_cast<size_t>(b)];
            band.first = std::max(1, static_cast<int>(std::ceil(centre / ratio / binHz)));
            const int last = std::min(bins - 1, static_cast<int>(centre * ratio / binHz));
            for (int k = band.first; k <= last; ++k) {
                const double f = std::log(k * binHz);
                band.weights.push_back(static_cast<float>(f < mid ? (f - lo) / (mid - lo) : (hi - f) / (hi - mid)));
            }
        }
    }

    Descriptor describe(std::span<const float> audio, const Gesture& gesture) const override {
        Descriptor d;
        d.duration = static_cast<float>(std::max(0.0, gesture.end - gesture.onset));
        d.trillRate = trillRate(gesture.pulses);

        const auto at = [&](double t) {
            return static_cast<size_t>(std::clamp(std::round(t * kAnalysisRate), 0.0, double(audio.size())));
        };
        const size_t from = at(gesture.onset);
        const std::span<const float> x = audio.subspan(from, std::max(from, at(gesture.end)) - from);
        if (x.empty())
            return d;

        const std::span<const float> sound = x.subspan(envelope(x, d));
        const auto attackLength = static_cast<size_t>(std::round(config.attackSeconds * kAnalysisRate));
        const std::span<const float> attack = sound.first(std::min(attackLength, sound.size()));
        const std::span<const float> body = sound.size() >= 2 * attackLength ? sound.subspan(attackLength) : sound;

        periodicity(body, d);

        Fft fft(config.fftSize);
        std::vector<float> power = spectrum(body, fft, false);
        float total = 0, low = 0;
        for (size_t k = static_cast<size_t>(floorBin); k < power.size(); ++k)
            total += power[k];
        for (size_t i = 0; i < lowWeights.size(); ++i)
            low += lowWeights[i] * power[static_cast<size_t>(floorBin) + i];
        d.lowEnergy = total > 0 ? clamp01(low / total) : 0;

        if (d.pitch > 0 && d.voicing >= config.envelopeMinVoicing)
            power = harmonicEnvelope(power, d.pitch);
        d.bands = shares(power);
        d.brightness = centroid(d.bands);

        power = spectrum(attack, fft, true);
        d.attackBrightness = centroid(shares(power));
        return d;
    }

private:
    float trillRate(const std::vector<double>& pulses) const {
        if (static_cast<int>(pulses.size()) < config.minTrillPulses)
            return 0;
        const double span = pulses.back() - pulses.front();
        return span > 0 ? static_cast<float>(static_cast<double>(pulses.size() - 1) / span) : 0.0f;
    }

    // Power spectrum summed over Hann frames of fftSize, hop apart; a shorter segment is one zero-padded frame with a
    // window of its own length. tapered: one frame with short Tukey tapers instead, so the first milliseconds (the
    // consonant) are not windowed away.
    std::vector<float> spectrum(std::span<const float> x, Fft& fft, bool tapered) const {
        const int n = config.fftSize;
        const auto bins = static_cast<size_t>(n / 2 + 1);
        std::vector<float> power(bins, 0.0f), frame(static_cast<size_t>(n)), mag(bins);

        const size_t length = std::min(x.size(), static_cast<size_t>(n));
        std::vector<float> own;
        if (tapered) {
            const size_t taper = std::max<size_t>(1, length / 8);
            own.assign(length, 1.0f);
            for (size_t i = 0; i < taper; ++i)
                own[i] = own[length - 1 - i] =
                    static_cast<float>(0.5 - 0.5 * std::cos(std::numbers::pi * (double(i) + 0.5) / double(taper)));
        } else if (length < static_cast<size_t>(n)) {
            own = hann(static_cast<int>(length));
        }
        const float* w = own.empty() ? window.data() : own.data();

        const size_t hop = static_cast<size_t>(config.hop);
        const size_t count = length < static_cast<size_t>(n) ? 1 : 1 + (x.size() - length + hop - 1) / hop;
        for (size_t f = 0; f < count; ++f) {
            const float* s = x.data() + std::min(f * hop, x.size() - length);
            for (size_t i = 0; i < length; ++i)
                frame[i] = s[i] * w[i];
            fft.magnitudes(frame, mag);
            for (size_t k = 0; k < bins; ++k)
                power[k] += mag[k] * mag[k];
        }
        return power;
    }

    // Square roots of band energy shares: unit Euclidean norm.
    Bands shares(const std::vector<float>& power) const {
        Bands e{};
        float sum = 0;
        for (size_t b = 0; b < bands.size(); ++b) {
            const float* p = power.data() + bands[b].first;
            for (size_t k = 0; k < bands[b].weights.size(); ++k)
                e[b] += p[k] * bands[b].weights[k];
            sum += e[b];
        }
        if (sum > 0)
            for (float& v : e)
                v = std::sqrt(v / sum);
        return e;
    }

    // Spectral envelope of a voiced sound: the peak over every window one harmonic spacing wide, held flat below the
    // fundamental. Band levels then follow the formants, not where the harmonics happen to fall, so a change of pitch
    // barely moves them.
    std::vector<float> harmonicEnvelope(const std::vector<float>& power, float pitch) const {
        const double binHz = kAnalysisRate / config.fftSize;
        const auto bins = static_cast<int>(power.size());
        const int half = std::max(1, static_cast<int>(std::lround(pitch / 2 / binHz)));
        const int fundamental = std::min(bins - 1, static_cast<int>(std::lround(pitch / binHz)));
        std::vector<float> env(power.size());
        for (int k = 0; k < bins; ++k) {
            const int lo = std::max(0, k - half), hi = std::min(bins - 1, k + half);
            env[static_cast<size_t>(k)] = *std::max_element(power.begin() + lo, power.begin() + hi + 1);
        }
        std::fill(env.begin(), env.begin() + fundamental, env[static_cast<size_t>(fundamental)]);
        return env;
    }

    // Amplitude-weighted mean band position: 0 all at bandLowHz .. 1 all at bandHighHz, on a log-Hz scale. Amplitudes
    // more than brightFloorDb under the strongest band do not count, so a noise floor does not brighten a quiet sound.
    float centroid(const Bands& b) const {
        const float floor = *std::max_element(b.begin(), b.end()) * std::pow(10.0f, -config.brightFloorDb / 20);
        float sum = 0, moment = 0;
        for (size_t i = 0; i < b.size(); ++i) {
            const float w = std::max(0.0f, b[i] - floor);
            sum += w;
            moment += w * static_cast<float>(i);
        }
        return sum > 0 ? moment / (sum * (kBandCount - 1)) : 0;
    }

    // YIN over frames of x: per frame, the period from the cumulative mean normalised difference d', and the
    // periodicity 1 - d(T) / (energy of both windows), about 1 for a clean tone and well under 0.5 for noise. Fills
    // voicing (voiced share of the energy), pitch (voiced-energy-weighted median) and noisiness (1 - mean periodicity).
    // Correlations by FFT.
    void periodicity(std::span<const float> x, Descriptor& d) const {
        const auto size = static_cast<int>(x.size());
        int tauMax = static_cast<int>(kAnalysisRate / config.minPitchHz);
        const int tauMin = static_cast<int>(kAnalysisRate / config.maxPitchHz);
        int w = static_cast<int>(config.pitchWindowSeconds * kAnalysisRate);
        if (size < w + tauMax) {
            w = std::min(w, size / 2);
            tauMax = std::min(tauMax, size - w);
        }
        if (tauMax < 2 * tauMin) {
            d.noisiness = 1; // too short to hold two periods of any pitch
            return;
        }

        const int frameLength = w + tauMax;
        const int n = Fft::nextValidSize(frameLength);
        Fft fft(n);
        const auto bins = static_cast<size_t>(n / 2 + 1);
        std::vector<float> a(static_cast<size_t>(n)), b(static_cast<size_t>(n)), corr(static_cast<size_t>(n));
        std::vector<std::complex<float>> fa(bins), fb(bins);
        std::vector<double> prefix(static_cast<size_t>(frameLength + 1));
        std::vector<float> dprime(static_cast<size_t>(tauMax + 1));

        struct Frame {
            float pitch, voicing, energy;
        };
        std::vector<Frame> frames;
        double energy = 0, periodic = 0;
        const int hop = std::max(1, static_cast<int>(config.pitchHopSeconds * kAnalysisRate));
        const int last = size - frameLength;
        for (int start = 0; start <= last; start += hop) {
            if (start + hop > last && start != last)
                start = last; // final frame flush with the end
            const float* s = x.data() + start;
            prefix[0] = 0;
            for (int i = 0; i < frameLength; ++i)
                prefix[static_cast<size_t>(i + 1)] = prefix[static_cast<size_t>(i)] + double(s[i]) * s[i];
            const double ea = prefix[static_cast<size_t>(w)];
            if (ea <= 0)
                continue;
            std::copy(s, s + w, a.begin());
            std::copy(s, s + frameLength, b.begin());
            fft.forward(a, fa);
            fft.forward(b, fb);
            for (size_t k = 0; k < bins; ++k)
                fa[k] = std::conj(fa[k]) * fb[k];
            fft.inverse(fa, corr); // corr[tau] = sum over t < w of s[t] s[t + tau]

            const auto diff = [&](int tau) {
                const double eb = prefix[static_cast<size_t>(tau + w)] - prefix[static_cast<size_t>(tau)];
                return std::max(0.0, ea + eb - 2.0 * corr[static_cast<size_t>(tau)]);
            };
            double running = 0;
            dprime[0] = 1;
            for (int tau = 1; tau <= tauMax; ++tau) {
                const double dt = diff(tau);
                running += dt;
                dprime[static_cast<size_t>(tau)] = running > 0 ? static_cast<float>(dt * tau / running) : 1.0f;
            }
            int best = -1;
            for (int tau = tauMin; tau <= tauMax; ++tau)
                if (dprime[static_cast<size_t>(tau)] < config.yinThreshold) {
                    while (tau < tauMax && dprime[static_cast<size_t>(tau + 1)] < dprime[static_cast<size_t>(tau)])
                        ++tau;
                    best = tau;
                    break;
                }
            if (best < 0)
                best = static_cast<int>(std::min_element(dprime.begin() + tauMin, dprime.end()) - dprime.begin());

            double period = best;
            if (best > tauMin && best < tauMax) {
                const double l = dprime[static_cast<size_t>(best - 1)], c = dprime[static_cast<size_t>(best)],
                             r = dprime[static_cast<size_t>(best + 1)];
                if (const double curve = l - 2 * c + r; curve > 0)
                    period += 0.5 * (l - r) / curve;
            }
            const double eb = prefix[static_cast<size_t>(best + w)] - prefix[static_cast<size_t>(best)];
            const auto p = static_cast<float>(std::clamp(1.0 - diff(best) / (ea + eb), 0.0, 1.0));
            frames.push_back({static_cast<float>(kAnalysisRate / period),
                              smoothstep(config.unvoicedPeriodicity, config.voicedPeriodicity, p),
                              static_cast<float>(ea)});
            energy += ea;
            periodic += ea * p;
        }
        if (energy <= 0)
            return;
        d.noisiness = static_cast<float>(1 - periodic / energy);

        float voiced = 0;
        for (const Frame& f : frames)
            voiced += f.energy * f.voicing;
        d.voicing = clamp01(voiced / static_cast<float>(energy));
        if (d.voicing < config.pitchMinVoicing)
            return;
        // Median rather than mean: robust to the odd octave error.
        std::sort(frames.begin(), frames.end(), [](const Frame& l, const Frame& r) { return l.pitch < r.pitch; });
        float acc = 0;
        for (const Frame& f : frames)
            if ((acc += f.energy * f.voicing) >= voiced / 2) {
                d.pitch = f.pitch;
                break;
            }
    }

    // RMS envelope on a 1 ms grid: attack is onset to peak, decay is peak to the first point decayDb below it (or the
    // end of the sound). Returns where the sound starts: the first point within startDb of the peak, so a gesture
    // that opens on silence or breath does not shift the attack window.
    size_t envelope(std::span<const float> x, Descriptor& d) const {
        const auto size = static_cast<int>(x.size());
        const int hop = std::max(1, static_cast<int>(0.001 * kAnalysisRate));
        const int half = std::max(1, static_cast<int>(config.envelopeSeconds * kAnalysisRate / 2));
        std::vector<double> prefix(x.size() + 1, 0.0);
        for (size_t i = 0; i < x.size(); ++i)
            prefix[i + 1] = prefix[i] + double(x[i]) * x[i];
        const auto level = [&](int centre) {
            const int lo = std::max(0, centre - half), hi = std::min(size, centre + half);
            return (prefix[static_cast<size_t>(hi)] - prefix[static_cast<size_t>(lo)]) / std::max(1, hi - lo);
        };
        int peak = 0;
        double peakLevel = -1;
        for (int i = 0; i < size; i += hop)
            if (const double l = level(i); l > peakLevel) {
                peakLevel = l;
                peak = i;
            }
        const double threshold = peakLevel * std::pow(10.0, -config.decayDb / 10.0);
        int fall = size;
        for (int i = peak; i < size; i += hop)
            if (level(i) < threshold) {
                fall = i;
                break;
            }
        d.attack = static_cast<float>(peak / kAnalysisRate);
        d.decay = static_cast<float>((fall - peak) / kAnalysisRate);
        const double audible = peakLevel * std::pow(10.0, -config.startDb / 10.0);
        int start = 0;
        while (start < peak && level(start) < audible)
            start += hop;
        return static_cast<size_t>(std::max(0, start - half));
    }

    DescriberConfig config;
    std::vector<float> window;
    std::vector<float> lowWeights; // per bin from floorBin: weight in lowEnergy
    std::array<Band, kBandCount> bands;
    int floorBin = 1;
};

}

std::unique_ptr<Describer> makeDescriber(const DescriberConfig& config) {
    return std::make_unique<SpectralDescriber>(config);
}

std::unique_ptr<Describer> makeDescriber() { return makeDescriber(DescriberConfig{}); }

}
