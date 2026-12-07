#include "interpret/interpreter.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>

namespace beatbox {

namespace {

constexpr int kTomHigh = static_cast<int>(Drum::TomHigh);
constexpr int kTomLow = static_cast<int>(Drum::TomLow);

bool isTom(int drum) { return drum >= kTomHigh && drum <= kTomLow; }

// Drums a vocal sound can stand for interchangeably: kick; snare and rim; hats and crash; toms.
constexpr std::array<std::uint8_t, kDrumCount> kFamily{0, 1, 1, 2, 2, 3, 3, 3, 2};

float finite(float x) { return std::isfinite(x) ? x : 0.0f; }

float smoothstep(float lo, float hi, float x) {
    const float t = std::clamp((x - lo) / (hi - lo), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

float signedStep(float lo, float hi, float x) { return 2 * smoothstep(lo, hi, x) - 1; }

// Same scale without saturating (up to +-2), so voices beyond one end of a scale still rank among themselves.
float signedLinear(float lo, float hi, float x) { return std::clamp(2 * (x - lo) / (hi - lo) - 1, -2.0f, 2.0f); }

// Describer bands are log-spaced 80 Hz..12 kHz, a factor of about 1.4 apart: band 2 is about 160 Hz, 6 about 600 Hz,
// 9 about 1.6 kHz. An open vowel ("a") puts its first two formants in 6..9, a closed one ("oo", "u") below.
float openness(const Descriptor& d) {
    float all = 0, open = 0;
    for (int b = 2; b <= 9; ++b) {
        const float e = finite(d.bands[static_cast<size_t>(b)]);
        all += e * e;
        if (b >= 6)
            open += e * e;
    }
    return all > 0 ? open / all : 0.0f;
}

// Members' pitch, geometric mean weighted by voicing: the centroid's plain mean counts unvoiced members too.
float voicePitch(const Analysis& analysis, const Voice& voice) {
    double sum = 0, weight = 0;
    for (int g : voice.gestures) {
        if (g < 0 || static_cast<size_t>(g) >= analysis.descriptors.size())
            continue;
        const Descriptor& d = analysis.descriptors[static_cast<size_t>(g)];
        if (d.pitch > 0 && std::isfinite(d.pitch) && d.voicing > 0) {
            sum += d.voicing * std::log2(d.pitch);
            weight += d.voicing;
        }
    }
    return weight > 0 ? static_cast<float>(std::exp2(sum / weight)) : 0.0f;
}

// Places each member of a class between the class's extremes: -1 .. 1, faded by how far apart the extremes are.
void relative(std::vector<std::array<float, kFeatureCount>>& features, Feature into, const std::vector<float>& raw,
              const std::vector<float>& membership, float spread) {
    float lo = 0, hi = 0;
    bool any = false;
    for (size_t v = 0; v < raw.size(); ++v)
        if (membership[v] >= 0.5f) {
            lo = any ? std::min(lo, raw[v]) : raw[v];
            hi = any ? std::max(hi, raw[v]) : raw[v];
            any = true;
        }
    if (!any || hi <= lo)
        return;
    const float fade = smoothstep(0, spread, hi - lo);
    for (size_t v = 0; v < raw.size(); ++v)
        if (membership[v] >= 0.5f)
            features[v][into] = (2 * (raw[v] - lo) / (hi - lo) - 1) * fade * membership[v];
}

struct Evidence {
    std::vector<std::array<float, kFeatureCount>> features;
    std::vector<float> pitch;      // Hz, 0 unknown
    std::vector<float> confidence; // voicing of the pitch, 0..1
};

Evidence evidence(const Analysis& analysis, const InterpreterConfig& c) {
    const size_t n = analysis.voices.size();
    Evidence e;
    e.features.assign(n, {});
    e.pitch.assign(n, 0);
    e.confidence.assign(n, 0);
    std::vector<float> tonal(n), hissy(n), darkness(n), brightness(n), length(n), semitones(n), pitched(n);
    for (size_t v = 0; v < n; ++v) {
        const Descriptor& d = analysis.voices[v].centroid;
        auto& f = e.features[v];
        const float voiced = smoothstep(c.voicedLow, c.voicedHigh, finite(d.voicing));
        const float bright = finite(d.brightness);
        // Unvoiced and bright enough to be a hiss; an unvoiced dark sound (a breathy "dum") is scored as tonal.
        hissy[v] = (1 - voiced) * smoothstep(c.hissFrom, c.hissFull, bright);
        tonal[v] = 1 - hissy[v];
        const float hissBright = smoothstep(c.hissDull, c.hissBright, bright);
        const float duration = std::max(finite(d.duration), 1e-3f);

        f[kOne] = 1;
        f[kVoiced] = 2 * voiced - 1;
        f[kHissBright] = hissy[v] * hissBright;
        f[kHissDark] = hissy[v] * (1 - hissBright);
        const float open = openness(d);
        // Bands follow the vowel only when voiced; a breathy sound's bands are its noise.
        f[kAttack] = signedStep(c.attackDark, c.attackBright, finite(d.attackBrightness));
        f[kOpen] = signedStep(c.openClosed, c.openOpen, open) * voiced;
        f[kLow] = signedStep(c.lowLow, c.lowHigh, finite(d.lowEnergy));
        f[kLong] = std::clamp(std::log2(duration / c.longCentre) / c.longOctaves, -1.0f, 1.0f);
        f[kHissLong] = f[kLong] * hissy[v];

        darkness[v] = -signedLinear(c.attackDark, c.attackBright, finite(d.attackBrightness))
                      - signedLinear(c.openClosed, c.openOpen, open) * voiced
                      + signedLinear(c.lowLow, c.lowHigh, finite(d.lowEnergy));
        brightness[v] = bright;
        length[v] = std::log2(duration);
        e.pitch[v] = voicePitch(analysis, analysis.voices[v]);
        e.confidence[v] = std::clamp(finite(d.voicing), 0.0f, 1.0f);
        semitones[v] = e.pitch[v] > 0 ? 12 * std::log2(e.pitch[v]) : 0.0f;
        pitched[v] = e.pitch[v] > 0 ? tonal[v] * e.confidence[v] : 0.0f;
    }
    relative(e.features, kDarkest, darkness, tonal, c.darkSpread);
    relative(e.features, kBrighter, brightness, hissy, c.brightSpread);
    relative(e.features, kLonger, length, hissy, c.lengthSpread);
    relative(e.features, kHigher, semitones, pitched, c.pitchSpread);
    return e;
}

// Same mapping as the arranger: swing moves each beat's off-beat 8th to `swing` of the beat.
double straighten(double beat, const Grid& grid) {
    if (grid.feel == Feel::Straight)
        return beat;
    const double swing = std::clamp(static_cast<double>(grid.swing), 0.3, 0.75);
    const double b = std::floor(beat), f = beat - b;
    return b + (f < swing ? f * 0.5 / swing : 0.5 + (f - swing) * 0.5 / (1 - swing));
}

class ScoringInterpreter final : public Interpreter {
public:
    explicit ScoringInterpreter(const InterpreterConfig& c) : config(c) {}

    std::vector<Drum> interpret(const Analysis& analysis, const Grid& grid, const ArrangeSettings& settings,
                                const Profile& profile, const ContextPrior& prior) const override {
        const size_t n = analysis.voices.size();
        if (n == 0)
            return {};
        const InterpreterConfig& c = config;
        const float w =
            c.contextLiteral + (c.contextProduced - c.contextLiteral) * std::clamp(settings.dial, 0.0f, 1.0f);
        const Evidence ev = evidence(analysis, c);

        std::vector<std::array<float, kDrumCount>> unary(n);
        for (size_t v = 0; v < n; ++v) {
            const Voice& voice = analysis.voices[v];
            const VoiceContext context = voiceContext(analysis, voice, grid);
            const auto match = profile.match(voice.centroid);
            for (int d = 0; d < kDrumCount; ++d) {
                const auto& weights = c.weights[static_cast<size_t>(d)];
                float fit = 0;
                for (int f = 0; f < kFeatureCount; ++f)
                    fit += weights[static_cast<size_t>(f)] * ev.features[v][static_cast<size_t>(f)];
                unary[v][static_cast<size_t>(d)] = fit + c.profileWeight * match[static_cast<size_t>(d)]
                                                   + w * prior.voiceScore(static_cast<Drum>(d), context);
            }
        }

        // Kit coexistence counts once per pair of drums present, not per pair of voices: an over-split drum is
        // still one part of the kit, so it neither pays nor earns twice.
        std::array<std::array<float, kDrumCount>, kDrumCount> pair{};
        for (int a = 0; a < kDrumCount; ++a)
            for (int b = 0; b < kDrumCount; ++b)
                pair[static_cast<size_t>(a)][static_cast<size_t>(b)] =
                    a == b ? 0.0f : w * c.pairWeight * prior.pairScore(static_cast<Drum>(a), static_cast<Drum>(b));

        // Overrides first, then voices with most hits: the beam settles the best-evidenced voices before the rest.
        std::vector<std::optional<Drum>> fixed(n);
        for (size_t v = 0; v < n && v < settings.overrides.size(); ++v)
            if (settings.overrides[v] && static_cast<int>(*settings.overrides[v]) < kDrumCount)
                fixed[v] = settings.overrides[v];
        std::vector<int> order(n);
        std::iota(order.begin(), order.end(), 0);
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
            const auto ua = static_cast<size_t>(a), ub = static_cast<size_t>(b);
            if (fixed[ua].has_value() != fixed[ub].has_value())
                return fixed[ua].has_value();
            return analysis.voices[ua].gestures.size() > analysis.voices[ub].gestures.size();
        });

        std::vector<std::vector<std::uint8_t>> candidates(n);
        for (size_t v = 0; v < n; ++v) {
            if (fixed[v]) {
                candidates[v] = {static_cast<std::uint8_t>(*fixed[v])};
                continue;
            }
            const float best = *std::max_element(unary[v].begin(), unary[v].end());
            for (int d = 0; d < kDrumCount; ++d)
                if (unary[v][static_cast<size_t>(d)] >= best - c.pruneMargin)
                    candidates[v].push_back(static_cast<std::uint8_t>(d));
        }

        const auto tomPair = [&](size_t a, int da, size_t b, int db) {
            if (ev.pitch[a] <= 0 || ev.pitch[b] <= 0)
                return 0.0f;
            // Semitones a above b, trusted as far as both are voiced.
            const float s = 12 * std::log2(ev.pitch[a] / ev.pitch[b]) * std::min(ev.confidence[a], ev.confidence[b]);
            if (da == db)
                return -c.sameTomSpread * smoothstep(c.sameTomFrom, c.sameTomFull, std::abs(s));
            const float against = (da < db ? -1.0f : 1.0f) * std::clamp(s / c.tomStep, -1.0f, 1.0f);
            return -c.tomOrder * std::max(0.0f, against);
        };

        // Voices that sound alike (closer than alikeRadius) lean towards one family of drums, so a sound the Grouper
        // split stays together and a voice joins the run of near-identical voices it belongs to.
        std::vector<std::vector<std::pair<std::uint32_t, float>>> alike(n); // per depth: (earlier depth, weight)
        for (size_t depth = 0; depth < n; ++depth)
            for (size_t k = 0; k < depth; ++k) {
                const float d = distance(analysis.voices[static_cast<size_t>(order[depth])].centroid,
                                         analysis.voices[static_cast<size_t>(order[k])].centroid);
                if (d < c.alikeRadius) {
                    const float u = 1 - (d / c.alikeRadius) * (d / c.alikeRadius);
                    alike[depth].push_back({static_cast<std::uint32_t>(k), c.alike * u * u});
                }
            }

        // Beam over voices in `order`. State k holds drums[k * depth ..] for the first `depth` voices of the order.
        const size_t width = static_cast<size_t>(std::max(1, c.beamWidth));
        std::vector<std::uint8_t> drums, nextDrums;
        std::vector<double> scores{0.0}, nextScores;
        std::vector<std::uint16_t> masks{0}, nextMasks;
        struct Candidate {
            double score;
            std::uint32_t parent;
            std::uint8_t drum;
        };
        std::vector<Candidate> pool;
        for (size_t depth = 0; depth < n; ++depth) {
            const auto v = static_cast<size_t>(order[depth]);
            pool.clear();
            for (size_t s = 0; s < scores.size(); ++s) {
                const std::uint8_t* assigned = drums.data() + s * depth;
                for (const std::uint8_t d : candidates[v]) {
                    double score = scores[s] + unary[v][d];
                    if (!(masks[s] & (1u << d)))
                        for (int e = 0; e < kDrumCount; ++e)
                            if (masks[s] & (1u << e))
                                score += pair[d][static_cast<size_t>(e)];
                    if (isTom(d))
                        for (size_t k = 0; k < depth; ++k)
                            if (isTom(assigned[k]))
                                score += tomPair(v, d, static_cast<size_t>(order[k]), assigned[k]);
                    for (const auto& [k, weight] : alike[depth])
                        if (kFamily[d] != kFamily[assigned[k]])
                            score -= weight;
                    pool.push_back({score, static_cast<std::uint32_t>(s), d});
                }
            }
            // Total order, so ties and the beam's cut are the same on every platform.
            const auto better = [](const Candidate& a, const Candidate& b) {
                if (a.score != b.score)
                    return a.score > b.score;
                return a.parent != b.parent ? a.parent < b.parent : a.drum < b.drum;
            };
            if (pool.size() > width) {
                std::nth_element(pool.begin(), pool.begin() + static_cast<std::ptrdiff_t>(width), pool.end(), better);
                pool.resize(width);
            }
            std::sort(pool.begin(), pool.end(), better);
            nextDrums.resize(pool.size() * (depth + 1));
            nextScores.resize(pool.size());
            nextMasks.resize(pool.size());
            for (size_t i = 0; i < pool.size(); ++i) {
                const Candidate& p = pool[i];
                std::copy_n(drums.data() + p.parent * depth, depth, nextDrums.data() + i * (depth + 1));
                nextDrums[i * (depth + 1) + depth] = p.drum;
                nextScores[i] = p.score;
                nextMasks[i] = static_cast<std::uint16_t>(masks[p.parent] | (1u << p.drum));
            }
            drums.swap(nextDrums);
            scores.swap(nextScores);
            masks.swap(nextMasks);
        }

        std::vector<Drum> result(n);
        for (size_t k = 0; k < n; ++k)
            result[static_cast<size_t>(order[k])] = static_cast<Drum>(drums[k]);
        return result;
    }

private:
    InterpreterConfig config;
};

}

VoiceContext voiceContext(const Analysis& analysis, const Voice& voice, const Grid& grid) {
    VoiceContext context;
    const int bars = std::max(1, grid.bars);
    const long loop = static_cast<long>(bars) * kStepsPerBar;
    const double bps = grid.bpm / 60;
    float total = 0, fill = 0;
    for (int g : voice.gestures) {
        if (g < 0 || static_cast<size_t>(g) >= analysis.gestures.size())
            continue;
        const double beat = straighten((analysis.gestures[static_cast<size_t>(g)].onset - grid.origin) * bps, grid);
        if (!std::isfinite(beat))
            continue;
        // The origin can sit a hair after the first onset: wrap rather than drop.
        long step = std::lround(beat * 4) % loop;
        if (step < 0)
            step += loop;
        context.steps[static_cast<size_t>(step % kStepsPerBar)] += 1;
        total += 1;
        if (step >= loop - kStepsPerBar / 2)
            fill += 1;
    }
    context.hitsPerBar = total / static_cast<float>(bars);
    context.fillShare = total > 0 ? fill / total : 0.0f;
    return context;
}

std::unique_ptr<Interpreter> makeInterpreter(const InterpreterConfig& config) {
    return std::make_unique<ScoringInterpreter>(config);
}

std::unique_ptr<Interpreter> makeInterpreter() { return makeInterpreter(InterpreterConfig{}); }

}
