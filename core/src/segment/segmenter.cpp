#include "segment/segmenter.h"

#include "dsp/db.h"
#include "dsp/fft.h"
#include "dsp/spectrum.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>

namespace beatbox {

namespace {

constexpr float kZeroDb = -120; // below any analogue noise floor: samples that are exactly zero

struct Pulse {
    size_t trough;
    size_t peak;
};

// Envelope frames throughout. last: peak of the latest rise merged in; the next dip is searched from there.
struct Span {
    size_t onset;
    size_t peak;
    size_t last;
};

// Energy of each block of `hop` samples.
std::vector<double> blockEnergies(std::span<const float> audio, size_t hop) {
    std::vector<double> blocks(audio.size() / hop);
    for (size_t b = 0; b < blocks.size(); ++b) {
        double sum = 0;
        for (size_t i = b * hop, e = i + hop; i < e; ++i)
            sum += static_cast<double>(audio[i]) * audio[i];
        blocks[b] = sum;
    }
    return blocks;
}

// RMS in dB over `window` blocks; frame f ends with block f (zeros before the take).
std::vector<float> envelope(std::span<const double> blocks, size_t hop, size_t window) {
    std::vector<float> env(blocks.size());
    const double norm = 1.0 / static_cast<double>(hop * window);
    double sum = 0;
    for (size_t f = 0; f < blocks.size(); ++f) {
        sum += blocks[f];
        if (f >= window)
            sum -= blocks[f - window];
        env[f] = powerToDb(static_cast<float>(std::max(sum, 0.0) * norm));
    }
    return env;
}

// Spectral flux of log-compressed magnitudes; frame i is centred on sample i * hop.
std::vector<float> spectralFlux(std::span<const float> audio, int fftSize, int hop, float compression) {
    float peak = 0;
    for (const float v : audio)
        peak = std::max(peak, std::abs(v));
    const size_t frames = audio.size() / static_cast<size_t>(hop) + 1;
    std::vector<float> flux(frames, 0.0f);
    if (peak <= 0)
        return flux;
    // A full-scale sine of amplitude `peak` has Hann-windowed magnitude peak * n / 4.
    const float gain = compression / (peak * static_cast<float>(fftSize) / 4);

    Fft fft(fftSize);
    const std::vector<float> window = hann(fftSize);
    const auto n = static_cast<size_t>(fftSize);
    std::vector<float> frame(n), prev(static_cast<size_t>(fft.bins()), 0.0f), cur(prev.size());
    const auto size = static_cast<std::ptrdiff_t>(audio.size());
    for (size_t i = 0; i < frames; ++i) {
        const std::ptrdiff_t start = static_cast<std::ptrdiff_t>(i * static_cast<size_t>(hop)) - fftSize / 2;
        for (size_t j = 0; j < n; ++j) {
            const std::ptrdiff_t s = start + static_cast<std::ptrdiff_t>(j);
            frame[j] = s >= 0 && s < size ? audio[static_cast<size_t>(s)] * window[j] : 0.0f;
        }
        fft.magnitudes(frame, cur);
        float sum = 0;
        for (size_t k = 0; k < cur.size(); ++k) {
            cur[k] = std::log1p(gain * cur[k]);
            sum += std::max(0.0f, cur[k] - prev[k]);
        }
        flux[i] = sum;
        std::swap(prev, cur);
    }
    return flux;
}

// Local maxima of the flux above its local mean plus delta.
std::vector<size_t> fluxPeaks(std::span<const float> flux, size_t radius, size_t before, size_t after, float delta) {
    std::vector<size_t> peaks;
    const float top = flux.empty() ? 0.0f : *std::max_element(flux.begin(), flux.end());
    if (top <= 0)
        return peaks;
    const float threshold = delta * top;
    std::vector<double> prefix(flux.size() + 1, 0.0);
    for (size_t i = 0; i < flux.size(); ++i)
        prefix[i + 1] = prefix[i] + flux[i];
    for (size_t i = 0; i < flux.size(); ++i) {
        if (flux[i] < threshold)
            continue;
        bool peak = true;
        for (size_t j = i > radius ? i - radius : 0, e = std::min(flux.size(), i + radius + 1); j < e && peak; ++j)
            peak = j < i ? flux[j] < flux[i] : flux[j] <= flux[i];
        if (!peak)
            continue;
        const size_t lo = i > before ? i - before : 0, hi = std::min(flux.size(), i + after + 1);
        const double mean = (prefix[hi] - prefix[lo]) / static_cast<double>(hi - lo);
        if (flux[i] >= mean + threshold)
            peaks.push_back(i);
    }
    return peaks;
}

// Peaks with at least `db` of rise before and fall after, each with the lowest point before it.
std::vector<Pulse> pulses(std::span<const float> env, float db) {
    std::vector<Pulse> out;
    bool rising = false;
    size_t lo = 0, hi = 0;
    for (size_t f = 1; f < env.size(); ++f) {
        if (!rising) {
            if (env[f] < env[lo])
                lo = f;
            else if (env[f] >= env[lo] + db) {
                rising = true;
                hi = f;
            }
        } else if (env[f] > env[hi]) {
            hi = f;
        } else if (env[f] <= env[hi] - db) {
            out.push_back({lo, hi});
            rising = false;
            lo = f;
        }
    }
    if (rising)
        out.push_back({lo, hi});
    return out;
}

// Last index of the run from `from` whose successive intervals of time(i) lie in [minPeriod, maxPeriod], with the
// longest at most `regularity` times the shortest.
template <typename Time>
size_t regularRun(size_t from, size_t count, Time time, double minPeriod, double maxPeriod, double regularity) {
    double shortest = maxPeriod, longest = minPeriod;
    size_t j = from;
    for (; j + 1 < count; ++j) {
        const auto d = static_cast<double>(time(j + 1) - time(j));
        if (d < minPeriod || d > maxPeriod || std::max(longest, d) > regularity * std::min(shortest, d))
            break;
        shortest = std::min(shortest, d);
        longest = std::max(longest, d);
    }
    return j;
}

class SpectralSegmenter final : public Segmenter {
public:
    explicit SpectralSegmenter(const SegmenterConfig& c) : config(c) {}

    std::vector<Gesture> segment(std::span<const float> audio) const override {
        const auto hop = static_cast<size_t>(std::max(1L, std::lround(config.hopSeconds * kAnalysisRate)));
        const auto window = static_cast<size_t>(std::max(1, config.windowHops));
        const std::vector<double> blocks = blockEnergies(audio, hop);
        const std::vector<float> env = envelope(blocks, hop, window);
        if (env.empty())
            return {};
        const float loudestFrame = *std::max_element(env.begin(), env.end());
        if (loudestFrame < config.floorDb)
            return {};

        // Digital silence (a zeroed lead-in) would drag the percentile down, so it is left out.
        std::vector<float> sorted;
        sorted.reserve(env.size());
        std::copy_if(env.begin(), env.end(), std::back_inserter(sorted), [](float v) { return v > kZeroDb; });
        const auto nth = sorted.begin()
                         + static_cast<std::ptrdiff_t>(config.noisePercentile * static_cast<float>(sorted.size() - 1));
        std::nth_element(sorted.begin(), nth, sorted.end());
        const float noise = *nth;
        if (loudestFrame < noise + config.noiseMarginDb)
            return {}; // nothing stands out of the noise
        const float gate = std::max(config.floorDb, noise + config.noiseMarginDb);

        const double frameRate = kAnalysisRate / static_cast<double>(hop);
        const auto toFrames = [&](double s) { return static_cast<size_t>(std::lround(s * frameRate)); };
        const auto onsetTime = [&](size_t f) { return static_cast<double>(f) / frameRate; };
        const double halfWindow = 0.5 * static_cast<double>(window) / frameRate;
        const auto centreTime = [&](size_t f) { return static_cast<double>(f + 1) / frameRate - halfWindow; };

        // Back from peak p to where the energy rise starts.
        const size_t maxAttack = toFrames(config.maxAttackSeconds), stall = toFrames(config.riseStallSeconds);
        const auto refine = [&](size_t p) {
            const float level = std::max(env[p] - config.attackDb, noise + config.riseToleranceDb);
            const size_t stop = p > maxAttack ? p - maxAttack : 0;
            size_t best = p;
            float low = env[p];
            for (size_t i = p; i > stop; --i) {
                const float v = env[i - 1];
                if (v < level)
                    return i;
                if (v > low + config.riseToleranceDb || best - (i - 1) > stall)
                    break;
                if (v <= low) {
                    low = v;
                    best = i - 1;
                }
            }
            return best;
        };

        std::vector<std::pair<size_t, size_t>> candidates; // onset, peak
        for (const Pulse& p : pulses(env, config.pulseDb))
            if (env[p.peak] >= gate)
                candidates.emplace_back(refine(p.peak), p.peak);

        const std::vector<float> flux = spectralFlux(audio, config.fluxFftSize, config.fluxHop, config.fluxCompression);
        const double fluxRate = kAnalysisRate / config.fluxHop;
        const auto toFluxFrames = [&](double s) { return static_cast<size_t>(std::lround(s * fluxRate)); };
        const size_t peakFrames = toFrames(config.peakSeconds), leadFrames = toFrames(0.005);
        for (const size_t i :
             fluxPeaks(flux, std::max<size_t>(1, toFluxFrames(config.fluxPeakRadius)),
                       toFluxFrames(config.fluxMeanBefore), toFluxFrames(config.fluxMeanAfter), config.fluxDelta)) {
            const size_t at = i * static_cast<size_t>(config.fluxHop) / hop;
            if (at >= env.size())
                continue;
            const auto first = env.begin() + static_cast<std::ptrdiff_t>(at > leadFrames ? at - leadFrames : 0);
            const auto last = env.begin() + static_cast<std::ptrdiff_t>(std::min(env.size(), at + peakFrames + 1));
            const auto p = static_cast<size_t>(std::max_element(first, last) - env.begin());
            if (env[p] >= gate)
                candidates.emplace_back(refine(p), p);
        }
        std::sort(candidates.begin(), candidates.end());

        // A new span starts where the energy, having fallen splitDipDb below the span's peak, rises splitRiseDb
        // again. Candidates in a decaying tail that do not rise are absorbed without moving the search for the dip.
        std::vector<Span> spans;
        for (const auto& [onset, peak] : candidates) {
            if (spans.empty()) {
                spans.push_back({onset, peak, peak});
                continue;
            }
            Span& s = spans.back();
            if (peak <= s.last)
                continue;
            const auto dip = static_cast<size_t>(std::min_element(env.begin() + static_cast<std::ptrdiff_t>(s.last),
                                                                  env.begin() + static_cast<std::ptrdiff_t>(peak) + 1)
                                                 - env.begin());
            const bool rises = env[peak] >= env[dip] + config.splitRiseDb;
            if (rises && env[dip] <= env[s.peak] - config.splitDipDb) {
                // The rise starts at the first candidate after the dip, often a consonant quieter than this peak.
                const auto first = std::lower_bound(candidates.begin(), candidates.end(), std::pair{dip, size_t{0}});
                const size_t start = first != candidates.end() ? std::min(onset, first->first) : onset;
                spans.push_back({std::max(dip, start), peak, peak});
            } else if (rises || env[peak] > env[s.peak]) {
                if (env[peak] > env[s.peak])
                    s.peak = peak;
                s.last = peak;
            }
        }
        if (spans.empty())
            return {};

        // Trill pulses on the short envelope. Starts (troughs) are steadier than peaks, whose place in a flat top
        // depends on the carrier.
        const auto pulseWindow = static_cast<size_t>(std::max(1, config.pulseWindowHops));
        std::vector<Pulse> envPulses = pulses(envelope(blocks, hop, pulseWindow), config.pulseDb);
        std::erase_if(envPulses, [&](const Pulse& p) { return env[p.peak] < gate; });
        const double pulseLag = 0.5 * static_cast<double>(pulseWindow) - 1;
        const auto pulseStart = [&](size_t k) { return static_cast<double>(envPulses[k].trough) - pulseLag; };
        const double minPeriod = frameRate / config.maxTrillHz, maxPeriod = frameRate / config.minTrillHz;
        const auto run = [&](size_t from, size_t count, const auto& start) {
            return regularRun(from, count, start, minPeriod, maxPeriod, config.trillRegularity);
        };

        // Frames covered by regular pulse runs. A pulse out of silence has its trough far back, so a start is taken
        // no earlier than half the longest period before its peak.
        const auto boundedStart = [&](size_t k) {
            return std::max(pulseStart(k), static_cast<double>(envPulses[k].peak) - maxPeriod / 2);
        };
        std::vector<std::pair<double, double>> rolls;
        for (size_t i = 0; i < envPulses.size();) {
            const size_t j = run(i, envPulses.size(), boundedStart);
            if (static_cast<int>(j - i + 1) >= config.minTrillPulses)
                rolls.emplace_back(boundedStart(i) - minPeriod, static_cast<double>(envPulses[j].peak));
            i = std::max(j, i + 1);
        }

        // A span joins the gesture before it when both lie in one trill, when it starts too soon after that
        // gesture's onset (consonant into vowel), or when it is a quiet release right after the gesture's energy
        // fell (the closing "k" of "tak").
        const size_t minGesture = toFrames(config.minGestureSeconds), closure = toFrames(config.closureSeconds);
        std::vector<Span> merged;
        size_t roll = 0, mergedRoll = SIZE_MAX;
        for (const Span& s : spans) {
            const auto at = static_cast<double>(s.onset);
            while (roll < rolls.size() && rolls[roll].second < at)
                ++roll;
            const size_t inRoll = roll < rolls.size() && rolls[roll].first <= at ? roll : SIZE_MAX;
            if (!merged.empty()) {
                Span& m = merged.back();
                bool belongs = (inRoll != SIZE_MAX && inRoll == mergedRoll) || s.onset - m.onset < minGesture;
                if (!belongs && env[s.peak] <= env[m.peak] + config.releaseDb) {
                    size_t fell = s.onset;
                    while (fell > m.peak && env[fell] < env[m.peak] - config.splitDipDb)
                        --fell;
                    belongs = s.onset - fell <= closure;
                }
                if (belongs) {
                    if (env[s.peak] > env[m.peak])
                        m.peak = s.peak;
                    continue;
                }
            }
            merged.push_back(s);
            mergedRoll = inRoll;
        }

        float loudest = config.floorDb;
        for (const Span& s : merged)
            loudest = std::max(loudest, env[s.peak]);

        std::vector<Gesture> gestures;
        gestures.reserve(merged.size());
        size_t pulse = 0;
        for (size_t g = 0; g < merged.size(); ++g) {
            const Span& s = merged[g];
            const float peakDb = env[s.peak];
            const double onset = onsetTime(s.onset);
            if (peakDb < loudest + config.loudnessFloorDb
                || (peakDb < loudest + config.breathDb && centreTime(s.peak) - onset > config.breathAttackSeconds))
                continue;

            const size_t limit = g + 1 < merged.size() ? merged[g + 1].onset : env.size();
            const float endLevel = std::max(peakDb + config.endDb, gate);
            size_t last = limit - 1;
            while (last > s.peak && env[last] < endLevel)
                --last;
            // Still sounding at the next onset: ends there.
            const double end = std::max(last + 1 == limit ? onsetTime(limit) : centreTime(last), onset + 1 / frameRate);

            Gesture& out = gestures.emplace_back(Gesture{onset, end, dbToAmp(peakDb - loudest), {}});

            while (pulse < envPulses.size() && envPulses[pulse].peak < s.onset)
                ++pulse;
            size_t stop = pulse;
            while (stop < envPulses.size() && envPulses[stop].peak <= last)
                ++stop;
            const auto start = [&](size_t k) { return std::max(static_cast<double>(s.onset), pulseStart(k)); };
            size_t bestFrom = 0, bestCount = 0;
            for (size_t i = pulse; i < stop;) {
                const size_t j = run(i, stop, start);
                if (j - i + 1 > bestCount) {
                    bestFrom = i;
                    bestCount = j - i + 1;
                }
                i = std::max(j, i + 1); // the interval that broke the run may start the next one
            }
            if (static_cast<int>(bestCount) >= config.minTrillPulses) {
                out.pulses.reserve(bestCount);
                for (size_t i = bestFrom; i < bestFrom + bestCount && start(i) / frameRate < end; ++i)
                    out.pulses.push_back(start(i) / frameRate);
            }
            pulse = stop;
        }
        return gestures;
    }

private:
    SegmenterConfig config;
};

}

std::unique_ptr<Segmenter> makeSegmenter(const SegmenterConfig& config) {
    return std::make_unique<SpectralSegmenter>(config);
}

std::unique_ptr<Segmenter> makeSegmenter() { return makeSegmenter(SegmenterConfig{}); }

}
