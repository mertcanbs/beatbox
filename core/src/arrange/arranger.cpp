#include "arrange/arranger.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace beatbox {

namespace {

constexpr double kOnGrid = 1e-6; // beats; snapped positions are exact multiples up to rounding

// Grid levels from coarsest: 8ths then finer, or 8th triplets then finer.
constexpr std::array<double, 3> kStraight{0.5, 0.25, 0.125};
constexpr std::array<double, 3> kTriplet{1.0 / 3, 1.0 / 6, 1.0 / 12};
constexpr std::array<double, 3> kFineCost{0, 1, 3}; // per level, in units of finePenalty

double smooth(double from, double to, double x) {
    if (to <= from)
        return x >= to ? 1 : 0;
    const double t = std::clamp((x - from) / (to - from), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

double lerp(double a, double b, double t) { return a + (b - a) * t; }

bool onMultiple(double x, double step) { return std::abs(x - std::round(x / step) * step) < kOnGrid; }

std::uint8_t toVelocity(double v) { return static_cast<std::uint8_t>(std::clamp(std::lround(v), 1L, 127L)); }

// The grid is built in straight beats; swing maps them to real beats by moving each beat's off-beat 8th to `swing`
// of the beat, stretching the 16ths either side with it.
struct Warp {
    double swing = 0.5;
    bool on = false;

    double toReal(double u) const {
        if (!on)
            return u;
        const double b = std::floor(u), f = u - b;
        return b + (f < 0.5 ? f * 2 * swing : swing + (f - 0.5) * 2 * (1 - swing));
    }
    double toStraight(double x) const {
        if (!on)
            return x;
        const double b = std::floor(x), f = x - b;
        return b + (f < swing ? f * 0.5 / swing : 0.5 + (f - swing) * 0.5 / (1 - swing));
    }
};

// Bar downbeat strongest, then beats, then the off-beat of the base level; finer positions are weak.
double metricWeight(double straight, double base) {
    if (onMultiple(straight, 4))
        return 1;
    if (onMultiple(straight, 1))
        return 0.6;
    if (onMultiple(straight, base))
        return 0;
    return -0.5;
}

enum class Kind : std::uint8_t { Plain, Grace, Spurious };

struct Event {
    double raw = 0;      // performed beat
    double target = 0;   // snapped beat
    double straight = 0; // target on the straight grid
    double end = 0;      // rolls: snapped landing beat
    double endStraight = 0;
    int gesture = 0;
    int voice = 0;
    int partner = -1; // grace: its main; spurious: the hit it repeats; plain: its grace, if any
    Drum drum = Drum::Kick;
    Kind kind = Kind::Plain;
    bool ghost = false;
    bool rolled = false;
};

class DialArranger final : public Arranger {
public:
    explicit DialArranger(const ArrangerConfig& c) : config(c) {}

    Pattern arrange(const Analysis& analysis, const Grid& grid, std::span<const Drum> voiceDrums,
                    float dial) const override {
        Pattern pattern;
        pattern.bpm = grid.bpm;
        pattern.bars = std::max(1, grid.bars);
        const auto& gestures = analysis.gestures;
        if (grid.bpm <= 0 || gestures.empty())
            return pattern;

        const double loop = 4.0 * pattern.bars;
        const double bps = grid.bpm / 60;
        const auto& steps = grid.feel == Feel::Triplet ? kTriplet : kStraight;
        const Warp warp{std::clamp(static_cast<double>(grid.swing), 0.3, 0.75), grid.feel == Feel::Swing};
        const auto beatOf = [&](double t) { return (t - grid.origin) * bps; };

        std::vector<int> voiceOf(gestures.size(), -1);
        const size_t voiceCount = std::min(analysis.voices.size(), voiceDrums.size());
        for (size_t v = 0; v < voiceCount; ++v)
            for (const int g : analysis.voices[v].gestures)
                if (g >= 0 && static_cast<size_t>(g) < gestures.size())
                    voiceOf[static_cast<size_t>(g)] = static_cast<int>(v);

        std::vector<Event> events;
        events.reserve(gestures.size());
        std::vector<int> last(voiceCount, -1); // per voice, the last hit kept as plain
        for (size_t g = 0; g < gestures.size(); ++g) {
            const int v = voiceOf[g];
            if (v < 0)
                continue;
            const Gesture& gesture = gestures[g];
            Event e;
            e.raw = beatOf(gesture.onset);
            e.gesture = static_cast<int>(g);
            e.voice = v;
            e.drum = voiceDrums[static_cast<size_t>(v)];
            e.rolled = gesture.pulses.size() >= 2;
            const int i = static_cast<int>(events.size());
            int& p = last[static_cast<size_t>(v)];
            if (p >= 0 && !e.rolled && !events[static_cast<size_t>(p)].rolled) {
                Event& a = events[static_cast<size_t>(p)];
                const Gesture& prev = gestures[static_cast<size_t>(a.gesture)];
                const double gap = gesture.onset - prev.onset;
                if (gap < config.doubleTriggerWindow && gesture.loudness < config.doubleTriggerRatio * prev.loudness) {
                    e.kind = Kind::Spurious;
                    e.partner = p;
                    events.push_back(e);
                    continue;
                }
                if (gap < config.flamWindow && a.partner < 0) {
                    a.kind = Kind::Grace;
                    a.partner = i;
                    e.partner = p;
                }
            }
            p = i;
            events.push_back(e);
        }

        snap(events, gestures, steps, warp, bps, grid.origin);
        const std::array<double, kDrumCount> base = evenedVelocities(events, gestures);

        const double q = smooth(0, config.quantiseFull, dial);
        const double even = smooth(0, config.dynamicsFull, dial);
        const double accent = smooth(config.accentStart, config.accentFull, dial) * config.accentDepth;
        const double spuriousLevel = 1 - smooth(config.doubleTriggerFade, config.quantiseFull, dial);
        const auto performed = [&](const Gesture& g) {
            return config.velocityFloor + std::clamp(g.loudness, 0.0f, 1.0f) * (127 - config.velocityFloor);
        };
        const auto produced = [&](const Event& e) {
            return e.ghost ? static_cast<double>(config.ghostVelocity)
                           : base[static_cast<size_t>(e.drum)] + accent * metricWeight(e.straight, steps[0]);
        };

        std::vector<Note>& notes = pattern.notes;
        notes.reserve(events.size() + 8);
        const auto emit = [&](double beat, double length, Drum drum, double velocity, int voice, int gesture) {
            if (beat < 0) {
                if (beat < -config.wrapBeats)
                    return;
                beat += loop;
                if (beat >= loop) // -epsilon + loop rounds to loop
                    beat = 0;
            } else if (beat >= loop) {
                if (beat >= loop + config.wrapBeats)
                    return;
                beat -= loop;
            }
            notes.push_back({beat, length, drum, toVelocity(velocity), voice, gesture});
        };

        for (const Event& e : events) {
            const Gesture& g = gestures[static_cast<size_t>(e.gesture)];
            const double length = e.drum == Drum::OpenHat || e.drum == Drum::Crash
                                      ? std::max(config.shortLength, (g.end - g.onset) * bps)
                                      : config.shortLength;
            const double beat = lerp(e.raw, e.target, q);
            switch (e.kind) {
            case Kind::Spurious:
                if (spuriousLevel > 0)
                    emit(beat, length, e.drum, performed(g) * spuriousLevel, e.voice, e.gesture);
                break;
            case Kind::Grace: {
                const Event& main = events[static_cast<size_t>(e.partner)];
                emit(beat, length, e.drum, lerp(performed(g), produced(main) * config.graceRatio, even), e.voice,
                     e.gesture);
                break;
            }
            case Kind::Plain:
                if (e.rolled)
                    emitRoll(e, g, q, even,
                             base[static_cast<size_t>(e.drum)] + accent * metricWeight(e.endStraight, steps[0]),
                             performed(g), dial, steps, bps, beatOf, emit);
                else
                    emit(beat, length, e.drum, lerp(performed(g), produced(e), even), e.voice, e.gesture);
                break;
            }
        }

        addImpliedHats(events, voiceDrums, base, steps, warp, loop, dial, accent, grid.bpm, emit);
        tidy(notes, loop);
        return pattern;
    }

private:
    ArrangerConfig config;

    // Coarsest grid position wins unless a finer one is clearly nearer; finer levels are free where the performance
    // is that dense. Grace and spurious hits follow the hit they belong to.
    void snap(std::vector<Event>& events, const std::vector<Gesture>& gestures, const std::array<double, 3>& steps,
              const Warp& warp, double bps, double origin) const {
        // Non-grace hits that carry a grid position, in performed order, on the straight grid.
        std::vector<int> plain;
        std::vector<double> at;
        plain.reserve(events.size());
        at.reserve(events.size());
        for (size_t i = 0; i < events.size(); ++i) {
            if (events[i].kind == Kind::Plain) {
                plain.push_back(static_cast<int>(i));
                at.push_back(warp.toStraight(events[i].raw));
            }
        }
        const double inf = std::numeric_limits<double>::infinity();
        for (size_t k = 0; k < plain.size(); ++k) {
            Event& e = events[static_cast<size_t>(plain[k])];
            const double u = at[k];
            // Density: the wider of the gaps to the neighbouring onsets, so an isolated sloppy hit is not dense.
            double before = inf, after = inf;
            for (size_t j = k; j-- > 0;)
                if (u - at[j] >= config.mergeBeats) {
                    before = u - at[j];
                    break;
                }
            for (size_t j = k + 1; j < plain.size(); ++j)
                if (at[j] - u >= config.mergeBeats) {
                    after = at[j] - u;
                    break;
                }
            const double ioi = before == inf ? after : after == inf ? before : std::max(before, after);
            double best = u, bestCost = inf;
            for (size_t level = 0; level < steps.size(); ++level) {
                const double step = steps[level];
                const double pos = std::round(u / step) * step;
                const double penalty = ioi <= config.denseRatio * step ? 0 : config.finePenalty * kFineCost[level];
                const double cost = std::abs(u - pos) + penalty;
                if (cost < bestCost - kOnGrid) {
                    best = pos;
                    bestCost = cost;
                }
            }
            e.straight = best;
            e.target = warp.toReal(best);
            if (e.rolled) {
                const double landing =
                    warp.toStraight((gestures[static_cast<size_t>(e.gesture)].pulses.back() - origin) * bps);
                e.endStraight = std::max(best, std::round(landing / steps[1]) * steps[1]);
                e.end = warp.toReal(e.endStraight);
            }
        }
        const double grace = config.flamGrace * bps;
        for (Event& e : events) {
            if (e.kind == Kind::Plain)
                continue;
            const Event& p = events[static_cast<size_t>(e.partner)];
            e.straight = p.straight;
            e.target = e.kind == Kind::Grace ? p.target - grace : p.target;
        }
    }

    // Per drum, the produced velocity of a typical hit: the drums keep their balance, the loudest at producedPeak.
    // Marks quiet snare hits as ghosts, which are left out of the snare's typical level.
    std::array<double, kDrumCount> evenedVelocities(std::vector<Event>& events,
                                                    const std::vector<Gesture>& gestures) const {
        std::vector<std::pair<int, float>> levels;
        levels.reserve(events.size());
        for (const Event& e : events)
            if (e.kind == Kind::Plain)
                levels.emplace_back(static_cast<int>(e.drum), gestures[static_cast<size_t>(e.gesture)].loudness);
        std::sort(levels.begin(), levels.end());
        std::array<double, kDrumCount> median{};
        float ghostBelow = 0;
        for (size_t lo = 0; lo < levels.size();) {
            size_t hi = lo;
            while (hi < levels.size() && levels[hi].first == levels[lo].first)
                ++hi;
            const int drum = levels[lo].first;
            if (drum == static_cast<int>(Drum::Snare)) {
                ghostBelow = config.ghostRatio * levels[lo + (hi - lo) / 2].second;
                while (lo < hi - 1 && levels[lo].second < ghostBelow)
                    ++lo;
            }
            median[static_cast<size_t>(drum)] = levels[lo + (hi - lo) / 2].second;
            lo = hi;
        }
        for (Event& e : events)
            e.ghost = e.kind == Kind::Plain && !e.rolled && e.drum == Drum::Snare
                      && gestures[static_cast<size_t>(e.gesture)].loudness < ghostBelow;
        const double loudest = *std::max_element(median.begin(), median.end());
        std::array<double, kDrumCount> base{};
        for (size_t d = 0; d < kDrumCount; ++d)
            base[d] = loudest > 0 ? config.producedPeak * median[d] / loudest : config.producedPeak;
        return base;
    }

    // Below rollSwitch one note per pulse, drawn toward an even spread; from there an even roll at a drummer's
    // subdivision nearest the performed rate. A crescendo into the landing note either way.
    template <typename BeatOf, typename Emit>
    void emitRoll(const Event& e, const Gesture& g, double q, double even, double landing, double performed, float dial,
                  const std::array<double, 3>& steps, double bps, BeatOf& beatOf, Emit& emit) const {
        const auto& pulses = g.pulses;
        const double first = beatOf(pulses.front()), lastPulse = beatOf(pulses.back());
        const double start = lerp(first, e.target, q), end = lerp(lastPulse, e.end, q);
        const auto velocity = [&](double t) {
            return lerp(performed, landing * (config.rollStartRatio + (1 - config.rollStartRatio) * t), even);
        };
        if (dial < config.rollSwitch) {
            const double n = static_cast<double>(pulses.size() - 1);
            for (size_t i = 0; i < pulses.size(); ++i) {
                const double t = static_cast<double>(i) / n;
                emit(lerp(beatOf(pulses[i]), lerp(e.target, e.end, t), q), config.shortLength, e.drum, velocity(t),
                     e.voice, e.gesture);
            }
            return;
        }
        const double performedStep = (lastPulse - first) / static_cast<double>(pulses.size() - 1);
        const std::array<double, 3> candidates{steps[1], steps[2], steps[2] / 2};
        double step = candidates[0];
        if (performedStep > 0)
            for (const double c : candidates)
                if (c / bps >= config.minRollInterval
                    && std::abs(std::log(c / performedStep)) < std::abs(std::log(step / performedStep)))
                    step = c;
        const long count = std::max(1L, std::lround((end - start) / step) + 1);
        for (long i = 0; i < count; ++i) {
            const double t = count > 1 ? static_cast<double>(i) / static_cast<double>(count - 1) : 1;
            emit(lerp(start, end, t), config.shortLength, e.drum, velocity(t), e.voice, e.gesture);
        }
    }

    // What a mouth cannot do at once. A regular closed hat that drops out under kick and snare gets those gaps
    // filled; with no hat at all, steady hats. Positions are on the straight grid, wrapped into the loop.
    template <typename Emit>
    void addImpliedHats(const std::vector<Event>& events, std::span<const Drum> voiceDrums,
                        const std::array<double, kDrumCount>& base, const std::array<double, 3>& steps,
                        const Warp& warp, double loop, float dial, double accent, double bpm, Emit& emit) const {
        if (dial <= config.fillStart && dial <= config.steadyStart)
            return;
        bool hasHat = false;
        for (const Drum d : voiceDrums)
            hasHat = hasHat || d == Drum::ClosedHat || d == Drum::OpenHat;
        const auto inLoop = [&](double u, double& out) {
            out = u < 0 ? u + loop : u >= loop ? u - loop : u;
            return out >= 0 && out < loop && u >= -config.wrapBeats && u < loop + config.wrapBeats;
        };
        const auto hat = [&](double u, double fade, double level) {
            emit(warp.toReal(u), config.shortLength, Drum::ClosedHat,
                 (level + accent * metricWeight(u, steps[0])) * fade, -1, -1);
        };

        if (!hasHat) {
            const double fade = smooth(config.steadyStart, config.steadyFull, dial);
            if (fade <= 0)
                return;
            const double step = bpm < config.slowBpm ? steps[1] : steps[0];
            const long slots = std::lround(loop / step);
            std::vector<char> crash(static_cast<size_t>(slots), 0);
            for (const Event& e : events) {
                double u;
                if (e.kind == Kind::Plain && e.drum == Drum::Crash && inLoop(e.straight, u) && onMultiple(u, step))
                    crash[static_cast<size_t>(std::lround(u / step) % slots)] = 1;
            }
            for (long k = 0; k < slots; ++k)
                if (!crash[static_cast<size_t>(k)])
                    hat(static_cast<double>(k) * step, fade, config.impliedHatVelocity);
            return;
        }

        const double fade = smooth(config.fillStart, config.fillFull, dial);
        if (fade <= 0)
            return;
        std::vector<double> hats;
        for (const Event& e : events) {
            double u;
            if (e.kind == Kind::Plain && e.drum == Drum::ClosedHat && inLoop(e.straight, u))
                hats.push_back(u);
        }
        if (static_cast<int>(hats.size()) < config.fillMinHits)
            return;
        // The hat's lattice: the coarsest step holding nearly all of its hits.
        double step = 0;
        for (const double c : {1.0, steps[0], steps[1]}) {
            const auto on = std::count_if(hats.begin(), hats.end(), [&](double u) { return onMultiple(u, c); });
            if (static_cast<double>(on) >= 0.9 * static_cast<double>(hats.size())) {
                step = c;
                break;
            }
        }
        if (step == 0)
            return;
        const long slots = std::lround(loop / step);
        enum : char { kEmpty, kHat, kUnder };
        std::vector<char> slot(static_cast<size_t>(slots), kEmpty);
        long played = 0, under = 0;
        const auto mark = [&](double u, bool isHat) {
            if (!onMultiple(u, step))
                return;
            char& s = slot[static_cast<size_t>(std::lround(u / step) % slots)];
            if (isHat && s != kHat) {
                played += 1;
                if (s == kUnder)
                    under -= 1;
                s = kHat;
            } else if (!isHat && s == kEmpty) {
                under += 1;
                s = kUnder;
            }
        };
        for (const double u : hats)
            mark(u, true);
        for (const Event& e : events) {
            double u;
            if (e.kind == Kind::Plain && inLoop(e.straight, u)) {
                if (e.drum == Drum::OpenHat)
                    mark(u, true);
                else if (e.drum == Drum::Kick || e.drum == Drum::Snare)
                    mark(u, false);
            }
        }
        const double n = static_cast<double>(slots);
        if (static_cast<double>(played) < config.fillMinOccupancy * n
            || static_cast<double>(played + under) < config.fillCoverage * n)
            return;
        for (long k = 0; k < slots; ++k)
            if (slot[static_cast<size_t>(k)] == kUnder)
                hat(static_cast<double>(k) * step, fade, base[static_cast<size_t>(Drum::ClosedHat)]);
    }

    // Sorts, merges one drum's hits on one tick, and ends each note before its drum's next hit (an open hat also
    // before the next closed hat), around the loop.
    void tidy(std::vector<Note>& notes, double loop) const {
        std::sort(notes.begin(), notes.end(), [](const Note& a, const Note& b) {
            if (a.beat != b.beat)
                return a.beat < b.beat;
            if (a.drum != b.drum)
                return a.drum < b.drum;
            return a.gesture > b.gesture; // real before implied
        });
        std::array<int, kDrumCount> lastOf;
        lastOf.fill(-1);
        size_t kept = 0;
        for (size_t i = 0; i < notes.size(); ++i) {
            const Note n = notes[i];
            int& l = lastOf[static_cast<size_t>(n.drum)];
            if (l >= 0 && n.beat - notes[static_cast<size_t>(l)].beat < config.mergeBeats) {
                Note& m = notes[static_cast<size_t>(l)];
                m.velocity = std::max(m.velocity, n.velocity);
                m.length = std::max(m.length, n.length);
                continue;
            }
            l = static_cast<int>(kept);
            notes[kept++] = n;
        }
        notes.resize(kept);

        const double inf = std::numeric_limits<double>::infinity();
        std::array<double, kDrumCount> next;
        next.fill(inf);
        for (auto it = notes.rbegin(); it != notes.rend(); ++it)
            next[static_cast<size_t>(it->drum)] = it->beat + loop;
        for (auto it = notes.rbegin(); it != notes.rend(); ++it) {
            const auto d = static_cast<size_t>(it->drum);
            double limit = next[d] - it->beat;
            const double closing = next[static_cast<size_t>(Drum::ClosedHat)] - it->beat;
            if (it->drum == Drum::OpenHat && closing > config.mergeBeats)
                limit = std::min(limit, closing);
            it->length = std::min(it->length, limit);
            next[d] = it->beat;
        }
    }
};

}

std::unique_ptr<Arranger> makeArranger(const ArrangerConfig& config) { return std::make_unique<DialArranger>(config); }

std::unique_ptr<Arranger> makeArranger() { return makeArranger(ArrangerConfig{}); }

}
