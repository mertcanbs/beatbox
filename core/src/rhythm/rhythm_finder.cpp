#include "rhythm/rhythm_finder.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace beatbox {

namespace {

constexpr int kBins = 256; // phase resolution of a beat; power of two
constexpr int kMask = kBins - 1;
constexpr int kPhaseStride = 2;
constexpr double kTriplet = 2.0 / 3;

using Table = std::array<float, kBins>;

struct Level {
    double pos; // fraction of a beat
    float weight;
    bool rigid; // fixed position: usable to fit tempo and phase
};

struct Lattice {
    std::array<Level, 6> levels{};
    int size = 0;
    void add(double pos, float weight, bool rigid = true) {
        levels[static_cast<size_t>(size++)] = {pos, weight, rigid};
    }
};

// swingKnown: the swing position was measured, so it may anchor the tempo fit.
Lattice lattice(Feel feel, double swing, const RhythmFinderConfig& c, bool swingKnown = true) {
    Lattice l;
    l.add(0, c.beatWeight);
    if (feel == Feel::Straight) {
        l.add(0.5, c.eighthWeight);
        l.add(0.25, c.sixteenthWeight);
        l.add(0.75, c.sixteenthWeight);
    } else if (feel == Feel::Swing) {
        // Grid::swing convention: the off-beat 8th sits at `swing`, 16ths stretch with it.
        l.add(swing, c.eighthWeight, swingKnown);
        l.add(swing / 2, c.sixteenthWeight, swingKnown);
        l.add((1 + swing) / 2, c.sixteenthWeight, swingKnown);
    } else {
        l.add(1.0 / 3, c.tripletWeight);
        l.add(2.0 / 3, c.tripletWeight);
        l.add(1.0 / 6, c.tripletSixthWeight);
        l.add(0.5, c.tripletSixthWeight);
        l.add(5.0 / 6, c.tripletSixthWeight);
    }
    return l;
}

constexpr int kKernelSteps = 32;              // per sigma
constexpr int kKernelSize = 4 * kKernelSteps; // the kernel is 0 beyond 4 sigma

struct Kernel {
    std::array<float, kKernelSize> g{};
    Kernel() {
        for (int i = 0; i < kKernelSize; ++i) {
            const double z = static_cast<double>(i) / kKernelSteps;
            g[static_cast<size_t>(i)] = static_cast<float>(std::exp(-0.5 * z * z));
        }
    }
};

const Kernel kKernel;

// Fit of an onset at each phase of the beat, minus its mean, so a lattice gains nothing from random onsets however
// dense it is.
void buildTable(const Lattice& l, double period, double sigma, Table& table) {
    const double scale = period / sigma * kKernelSteps; // beats to kernel steps
    double sum = 0;
    for (int b = 0; b < kBins; ++b) {
        const double u = (b + 0.5) / kBins;
        float best = 0;
        for (int i = 0; i < l.size; ++i) {
            const Level& level = l.levels[static_cast<size_t>(i)];
            double d = std::abs(u - level.pos);
            d = std::min(d, 1 - d);
            const auto z = static_cast<int>(d * scale + 0.5);
            if (z < kKernelSize)
                best = std::max(best, level.weight * kKernel.g[static_cast<size_t>(z)]);
        }
        table[static_cast<size_t>(b)] = best;
        sum += best;
    }
    const auto mean = static_cast<float>(sum / kBins);
    for (float& v : table)
        v -= mean;
}

double frac(double x) { return x - std::floor(x); }

int binOf(double beats) { return static_cast<int>(frac(beats) * kBins) & kMask; }

struct Onsets {
    std::vector<double> t;
    std::vector<float> w;    // loudness weight
    std::vector<float> loud; // raw loudness
    double weightSum = 0;
};

struct Pulse {
    double period = 0.5; // s per beat
    double phase = 0;    // s, time of some beat
};

class ScoringRhythmFinder final : public RhythmFinder {
public:
    explicit ScoringRhythmFinder(const RhythmFinderConfig& c) : config(c) {}

    Grid find(std::span<const Gesture> gestures, double duration, std::optional<HostTiming> host) const override {
        Onsets o;
        o.t.reserve(gestures.size());
        o.w.reserve(gestures.size());
        o.loud.reserve(gestures.size());
        for (const Gesture& g : gestures) {
            if (!std::isfinite(g.onset))
                continue;
            const float loud = std::isfinite(g.loudness) ? std::clamp(g.loudness, 0.0f, 1.0f) : 1.0f;
            o.t.push_back(g.onset);
            o.loud.push_back(loud);
            o.w.push_back(config.loudnessFloor + (1 - config.loudnessFloor) * loud);
            o.weightSum += o.w.back();
        }
        const int n = static_cast<int>(o.t.size());

        Grid grid;
        Pulse pulse;
        if (host && std::isfinite(host->bpm) && host->bpm > 0 && std::isfinite(host->beatAtStart)) {
            grid.fromHost = true;
            grid.confidence = 1;
            pulse.period = 60 / host->bpm;
            pulse.phase = -host->beatAtStart * pulse.period; // host beat 0
            if (n == 0) {
                grid.origin = pulse.phase + 4 * std::floor(host->beatAtStart / 4) * pulse.period;
            } else {
                detectFeel(o, pulse, grid);
                grid.origin = pulse.phase + hostDownbeat(o, pulse) * pulse.period;
            }
        } else if (n < config.minOnsets) {
            fallback(o, pulse, grid);
        } else {
            Feel feel = Feel::Straight;
            grid.confidence = search(o, pulse, feel);
            refine(o, lattice(feel, config.searchSwing, config, false), pulse);
            detectFeel(o, pulse, grid);
            if (grid.feel != Feel::Straight || feel != Feel::Straight)
                refine(o, lattice(grid.feel, grid.swing, config), pulse);
            grid.origin = pulse.phase + downbeat(o, pulse) * pulse.period;
            // Rounding must not push a first onset that sits on the downbeat to just before the loop.
            if (grid.origin > o.t.front() && grid.origin - o.t.front() < 1e-6)
                grid.origin = o.t.front();
        }
        grid.bpm = 60 / pulse.period;
        grid.bars = bars(o, pulse.period, grid.origin, duration);
        return grid;
    }

private:
    double tempoPrior(double bpm) const {
        const double lo = std::log2(config.preferredMinBpm / bpm);
        const double hi = std::log2(bpm / config.preferredMaxBpm);
        const double d = std::max({lo, hi, 0.0}) / config.tempoPriorOctaves;
        return std::exp(-0.5 * d * d);
    }

    // 1 when a phrase spanning this many beats from its first downbeat ends in the last beat of a bar or on a later
    // downbeat, as phrases do; falls off outside.
    double closureOf(double beats) const {
        const double q = std::fmod(beats, 4.0);
        const double end = 4 - config.closureBeats;
        double d = q >= end ? 0 : end - q;
        if (beats >= 4 - config.onBeatTolerance)
            d = std::min(d, q);
        const double z = d / config.onBeatTolerance;
        return std::exp(-0.5 * z * z);
    }

    bool rivals(double a, double b) const {
        const double r = std::log2(a / b);
        const double nearest = std::clamp(std::round(r), -1.0, 1.0);
        return std::abs(r - nearest) > std::log2(1 + config.octaveTolerance);
    }

    // Coarse search over tempo, phase and lattice. Returns the confidence.
    float search(const Onsets& o, Pulse& pulse, Feel& feel) const {
        const double t0 = o.t.front();
        size_t count = 0;
        double weightSum = 0;
        while (count < o.t.size() && o.t[count] - t0 <= config.searchSeconds)
            weightSum += o.w[count++];
        if (weightSum <= 0)
            return 0;

        constexpr std::array<Feel, 3> feels{Feel::Straight, Feel::Swing, Feel::Triplet};
        std::array<Lattice, 3> lattices{};
        for (size_t f = 0; f < feels.size(); ++f)
            lattices[f] = lattice(feels[f], config.searchSwing, config);

        float meanLoud = 0;
        for (size_t i = 0; i < count; ++i)
            meanLoud += o.loud[i];
        meanLoud /= static_cast<float>(count);
        std::vector<float> accent(count);
        for (size_t i = 0; i < count; ++i)
            accent[i] = config.accentWeight * (o.loud[i] - meanLoud) / static_cast<float>(count);
        Lattice beats;
        beats.add(0, 1);

        const bool whole = count == o.t.size();
        const double span = o.t[count - 1] - t0;
        const auto phases = static_cast<size_t>(kBins / kPhaseStride);

        std::vector<int> bins(count);
        std::vector<std::pair<double, float>> perTempo; // bpm, best score
        Table table, beatTable;
        std::vector<float> accentAt(phases), closureAt(phases);
        float best = -1e9f;
        double bestBpm = config.fallbackBpm;
        for (double bpm = config.minBpm; bpm <= config.maxBpm * (1 + 1e-9); bpm *= 1 + config.tempoStep) {
            const double period = 60 / bpm;
            for (size_t i = 0; i < count; ++i)
                bins[i] = binOf((o.t[i] - t0) / period);
            const auto prior = static_cast<float>(tempoPrior(bpm));
            // Loud onsets on the beat, soft ones between.
            buildTable(beats, period, config.timingSigma, beatTable);
            for (int m = 0; m < kBins; m += kPhaseStride) {
                float a = 0;
                for (size_t i = 0; i < count; ++i)
                    a += accent[i] * beatTable[static_cast<size_t>((bins[i] - m) & kMask)];
                const auto p = static_cast<size_t>(m / kPhaseStride);
                accentAt[p] = a;
                // Phase m puts a beat m / kBins of a beat after the first onset; the first downbeat follows the
                // rule in downbeat(), minus the loudness test.
                const double f = static_cast<double>(m) / kBins;
                const double beatsToEnd = span / period - (f >= 1 - config.pickupOffset ? f - 1 : f);
                closureAt[p] = whole ? config.closureWeight * static_cast<float>(closureOf(beatsToEnd)) : 0;
            }
            float tempoBest = -1e9f;
            for (size_t f = 0; f < feels.size(); ++f) {
                buildTable(lattices[f], period, config.timingSigma, table);
                for (int m = 0; m < kBins; m += kPhaseStride) {
                    float s = 0;
                    for (size_t i = 0; i < count; ++i)
                        s += o.w[i] * table[static_cast<size_t>((bins[i] - m) & kMask)];
                    const auto p = static_cast<size_t>(m / kPhaseStride);
                    s = static_cast<float>(s / weightSum) + accentAt[p];
                    s = (s > 0 ? s * prior : s / prior) + closureAt[p];
                    tempoBest = std::max(tempoBest, s);
                    if (s > best) {
                        best = s;
                        bestBpm = bpm;
                        pulse = {period, t0 + period * m / kBins};
                        feel = feels[f];
                    }
                }
            }
            perTempo.emplace_back(bpm, tempoBest);
        }

        float rival = 0;
        for (const auto& [bpm, s] : perTempo)
            if (rivals(bpm, bestBpm))
                rival = std::max(rival, s);
        if (best <= 0)
            return 0;
        const float margin = std::clamp(config.confidenceGain * (best - rival) / best, 0.0f, 1.0f);
        const float quality = std::min(1.0f, best / config.goodScore);
        const float amount =
            std::min(1.0f, static_cast<float>(o.t.size()) / static_cast<float>(config.fullConfidenceOnsets));
        return margin * quality * amount;
    }

    // Least-squares fit of period and phase to the onsets near rigid grid lines, over a window that doubles until it
    // covers the take, so a slightly wrong coarse tempo cannot lose track late in a long take.
    void refine(const Onsets& o, const Lattice& l, Pulse& pulse) const {
        const double t0 = o.t.front();
        const double span = o.t.back() - t0;
        for (double window = config.searchSeconds;; window *= 2) {
            for (int pass = 0; pass < 2; ++pass) {
                double sv = 0, sc = 0, st = 0, scc = 0, sct = 0;
                for (size_t i = 0; i < o.t.size() && o.t[i] - t0 <= window; ++i) {
                    const double x = (o.t[i] - pulse.phase) / pulse.period;
                    const double k = std::floor(x);
                    const double u = x - k;
                    double bestD = 1, c = 0;
                    const Level* level = nullptr;
                    for (int j = 0; j < l.size; ++j) {
                        const Level& lv = l.levels[static_cast<size_t>(j)];
                        double d = u - lv.pos, shift = 0;
                        if (d > 0.5) {
                            d -= 1;
                            shift = 1;
                        } else if (d < -0.5) {
                            d += 1;
                            shift = -1;
                        }
                        if (std::abs(d) < std::abs(bestD)) {
                            bestD = d;
                            c = k + shift + lv.pos;
                            level = &lv;
                        }
                    }
                    if (!level || !level->rigid || std::abs(bestD) * pulse.period > config.inlierSeconds)
                        continue;
                    const double v = o.w[i] * level->weight;
                    sv += v;
                    sc += v * c;
                    st += v * o.t[i];
                    scc += v * c * c;
                    sct += v * c * o.t[i];
                }
                const double den = sv * scc - sc * sc;
                if (sv <= 0 || den <= 1e-9 * sv * sv)
                    return;
                const double period = (sv * sct - sc * st) / den;
                if (!(period > 0.9 * pulse.period && period < 1.1 * pulse.period))
                    return;
                pulse = {period, (st - period * sc) / sv};
            }
            if (window >= span)
                return;
        }
    }

    float fit(const Onsets& o, const Pulse& pulse, const Lattice& l) const {
        Table table;
        buildTable(l, pulse.period, config.timingSigma, table);
        double s = 0;
        for (size_t i = 0; i < o.t.size(); ++i)
            s += o.w[i] * table[static_cast<size_t>(binOf((o.t[i] - pulse.phase) / pulse.period))];
        return o.weightSum > 0 ? static_cast<float>(s / o.weightSum) : 0;
    }

    void detectFeel(const Onsets& o, const Pulse& pulse, Grid& grid) const {
        grid.feel = Feel::Straight;
        grid.swing = 0.5f;
        std::vector<double> offbeats;
        int thirds = 0; // onsets nearer 1/3 than 1/4 of a beat: triplets, not swing
        for (const double t : o.t) {
            const double u = frac((t - pulse.phase) / pulse.period);
            if (u > 0.42 && u < config.maxSwing)
                offbeats.push_back(u);
            thirds += u > 0.2917 && u < 0.4167;
        }
        if (static_cast<int>(offbeats.size()) < config.minOffbeats)
            return;
        const auto mid = offbeats.begin() + static_cast<std::ptrdiff_t>(offbeats.size() / 2);
        std::nth_element(offbeats.begin(), mid, offbeats.end());
        const double swing = std::min(*mid, kTriplet);
        if (swing < config.minSwing)
            return;
        const float straight = fit(o, pulse, lattice(Feel::Straight, 0.5, config)) + config.feelMargin;
        // Off-beats near 2/3 with onsets near 1/3 as well: triplets rather than swung 16ths.
        if (swing >= config.tripletSwing && thirds >= config.minOffbeats
            && static_cast<float>(thirds) >= config.tripletShare * static_cast<float>(offbeats.size())) {
            if (fit(o, pulse, lattice(Feel::Triplet, kTriplet, config)) > straight) {
                grid.feel = Feel::Triplet;
                grid.swing = static_cast<float>(kTriplet);
            }
            return;
        }
        if (fit(o, pulse, lattice(Feel::Swing, swing, config)) > straight) {
            grid.feel = Feel::Swing;
            grid.swing = static_cast<float>(swing);
        }
    }

    // Beat index (from pulse.phase) of the first downbeat: the first onset's beat, unless the take obviously starts
    // with a pickup.
    double downbeat(const Onsets& o, const Pulse& pulse) const {
        const double x0 = (o.t.front() - pulse.phase) / pulse.period;
        const double k0 = std::round(x0);
        if (std::abs(x0 - k0) > config.pickupOffset)
            return std::ceil(x0); // starts off the beat: lead-in to the next one
        float lead = 0, next = 0, loudest = 0;
        for (size_t i = 0; i < o.t.size(); ++i) {
            const double x = (o.t[i] - pulse.phase) / pulse.period;
            loudest = std::max(loudest, o.loud[i]);
            if (x < k0 + 1 - config.onBeatTolerance)
                lead = std::max(lead, o.loud[i]);
            else if (x <= k0 + 1 + config.onBeatTolerance)
                next = std::max(next, o.loud[i]);
        }
        if (next >= config.pickupLoudness * lead && next >= config.pickupAccent * loudest)
            return k0 + 1;
        return k0;
    }

    // Host beat of the first downbeat: the bar line at or before the first onset, or the next one when the take
    // starts in the second half of a bar and has an onset on that bar line.
    double hostDownbeat(const Onsets& o, const Pulse& pulse) const {
        const double x0 = (o.t.front() - pulse.phase) / pulse.period;
        double bar = 4 * std::floor((x0 + config.onBeatTolerance) / 4);
        if (x0 - bar >= 2)
            for (const double t : o.t)
                if (std::abs((t - pulse.phase) / pulse.period - (bar + 4)) <= config.onBeatTolerance)
                    return bar + 4;
        return bar;
    }

    void fallback(const Onsets& o, Pulse& pulse, Grid& grid) const {
        double bpm = config.fallbackBpm;
        if (o.t.size() >= 2) {
            std::vector<double> gaps;
            for (size_t i = 1; i < o.t.size(); ++i)
                if (o.t[i] > o.t[i - 1])
                    gaps.push_back(o.t[i] - o.t[i - 1]);
            if (!gaps.empty()) {
                const auto mid = gaps.begin() + static_cast<std::ptrdiff_t>(gaps.size() / 2);
                std::nth_element(gaps.begin(), mid, gaps.end());
                bpm = 60 / *mid;
                // Fold into one octave from the bottom of the preferred range.
                while (bpm < config.preferredMinBpm)
                    bpm *= 2;
                while (bpm >= 2 * config.preferredMinBpm)
                    bpm /= 2;
            }
        }
        pulse.period = 60 / bpm;
        pulse.phase = o.t.empty() ? 0 : o.t.front();
        grid.origin = pulse.phase;
        grid.confidence = 0;
    }

    int bars(const Onsets& o, double period, double origin, double duration) const {
        if (o.t.empty())
            return std::max(1, static_cast<int>(std::ceil((duration - origin) / (4 * period) - 1e-9)));
        const double last = (o.t.back() - origin) / period / 4; // in bars
        const double nearest = std::round(last);
        int needed = 0;
        if (nearest >= 1 && std::abs(last - nearest) * 4 <= config.onBeatTolerance)
            needed = static_cast<int>(nearest); // ends on a downbeat: the final hit wraps to the loop start
        else
            needed = std::max(1, static_cast<int>(std::floor(last)) + 1);
        int preferred = 1;
        while (preferred < needed && preferred < 8)
            preferred *= 2;
        if (preferred < needed)
            preferred = (needed + 3) / 4 * 4;
        return preferred - last <= config.padBars ? preferred : needed;
    }

    RhythmFinderConfig config;
};

}

std::unique_ptr<RhythmFinder> makeRhythmFinder(const RhythmFinderConfig& config) {
    return std::make_unique<ScoringRhythmFinder>(config);
}

std::unique_ptr<RhythmFinder> makeRhythmFinder() { return makeRhythmFinder(RhythmFinderConfig{}); }

}
