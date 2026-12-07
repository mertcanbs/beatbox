#include "rhythm/rhythm_finder.h"
#include "support/signals.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace beatbox;

namespace {

constexpr double kTwoThirds = 2.0 / 3;

struct Hit {
    double beat;
    float loudness;
};

struct Groove {
    std::string name;
    std::vector<Hit> bar; // one bar, beats in [0, 4)
    Feel feel = Feel::Straight;
    double swing = 0.5;
};

std::vector<Hit> repeatBeat(std::initializer_list<Hit> beat) {
    std::vector<Hit> bar;
    for (int b = 0; b < 4; ++b)
        for (const Hit& h : beat)
            bar.push_back({b + h.beat, h.loudness});
    return bar;
}

Groove swung(double r) {
    return {"swing " + std::to_string(r).substr(0, 4),
            {{0, 1}, {r, 0.4f}, {1, 0.9f}, {1 + r, 0.4f}, {2, 1}, {2 + r, 0.5f}, {3, 0.9f}, {3 + r, 0.4f}},
            Feel::Swing,
            r};
}

std::vector<Groove> grooves() {
    return {
        {"rock", {{0, 1}, {.5, .4f}, {1, .9f}, {1.5, .4f}, {2, 1}, {2.5, .6f}, {3, .9f}, {3.5, .4f}}},
        {"quarters", {{0, 1}, {1, .9f}, {2, 1}, {3, .9f}}},
        {"funk16",
         {{0, 1},
          {.25, .3f},
          {.5, .4f},
          {.75, .7f},
          {1, .9f},
          {1.5, .4f},
          {1.75, .3f},
          {2.25, .8f},
          {2.5, .4f},
          {3, .9f},
          {3.25, .3f},
          {3.5, .4f},
          {3.75, .6f}}},
        {"boombap", {{0, 1}, {.75, .8f}, {1, .9f}, {2.5, .8f}, {3, .9f}}},
        {"halftime", {{0, 1}, {.5, .4f}, {1, .4f}, {1.5, .4f}, {2, .9f}, {2.5, .4f}, {3, .4f}, {3.5, .7f}}},
        {"hats16", repeatBeat({{0, .9f}, {.25, .4f}, {.5, .6f}, {.75, .4f}})},
        swung(0.58),
        swung(0.62),
        swung(0.66),
        {"shuffle",
         {{0, 1}, {1, .9f}, {1 + kTwoThirds, .5f}, {2, 1}, {2 + kTwoThirds, .7f}, {3, .9f}},
         Feel::Swing,
         kTwoThirds},
        {"triplet", repeatBeat({{0, .9f}, {1.0 / 3, .4f}, {2.0 / 3, .5f}}), Feel::Triplet, kTwoThirds},
        {"triplet sparse",
         {{0, 1},
          {2.0 / 3, .6f},
          {1, .9f},
          {1 + 1.0 / 3, .5f},
          {2, 1},
          {2 + 2.0 / 3, .7f},
          {3, .9f},
          {3 + 1.0 / 3, .4f},
          {3 + 2.0 / 3, .5f}},
         Feel::Triplet,
         kTwoThirds},
    };
}

struct Performance {
    std::vector<Gesture> gestures;
    std::vector<double> beats; // true beat of each gesture from the first downbeat
    double duration = 0;
    double origin = 0; // true first downbeat
    int bars = 1;
};

struct Options {
    double bpm = 100;
    int bars = 2;
    double jitter = 0.015; // s, standard deviation
    std::uint64_t seed = 1;
    bool fill = false;   // last two beats become a run
    bool crash = false;  // final hit on the downbeat after the last bar
    bool pickup = false; // two 16ths before the first downbeat
    double start = 0.4;  // s, first downbeat
};

Performance perform(const Groove& groove, const Options& o) {
    test::Noise noise(o.seed);
    const double beat = 60 / o.bpm;
    std::vector<Hit> hits;
    if (o.pickup)
        hits.insert(hits.end(), {{-0.5, .5f}, {-0.25, .6f}});
    for (int b = 0; b < o.bars; ++b) {
        const bool last = b == o.bars - 1;
        for (const Hit& h : groove.bar)
            if (!(o.fill && last && h.beat >= 2))
                hits.push_back({4.0 * b + h.beat, h.loudness});
        if (o.fill && last) {
            const int n = groove.feel == Feel::Straight ? 8 : 6; // 16ths, or 8th triplets in a swung groove
            for (int s = 0; s < n; ++s)
                hits.push_back({4.0 * b + 2 + s * 2.0 / n, 0.5f + 0.05f * static_cast<float>(s)});
        }
    }
    if (o.crash)
        hits.push_back({4.0 * o.bars, 1});

    Performance p;
    p.origin = o.start;
    p.bars = o.bars;
    std::vector<std::pair<Gesture, double>> played;
    for (const Hit& h : hits) {
        const double t = std::max(0.0, o.start + h.beat * beat + o.jitter * noise.gaussian());
        const float loud = std::clamp(h.loudness + 0.08f * noise.next(), 0.05f, 1.0f);
        played.push_back({{t, t + 0.08, loud, {}}, h.beat});
    }
    std::sort(played.begin(), played.end(), [](const auto& a, const auto& b) { return a.first.onset < b.first.onset; });
    for (const auto& [g, b] : played) {
        p.gestures.push_back(g);
        p.beats.push_back(b);
    }
    p.duration = p.gestures.back().onset + 0.6;
    return p;
}

// -1 half, 0 exact, 1 double, other: wrong pulse. Within 2%.
int octave(double found, double truth) {
    for (const int k : {-1, 0, 1})
        if (std::abs(found / (truth * std::exp2(k)) - 1) <= 0.02)
            return k;
    return 9;
}

struct Stats {
    int cases = 0, pulse = 0, exact = 0, origin = 0, bars = 0, feel = 0, swing = 0, swingCases = 0;
    int notes = 0, placed = 0; // placed: within an 8th of a beat of its true position (bar rotation allowed)
    double worstTempo = 0;     // relative error, exact-octave cases
    void add(const Grid& g, const Performance& p, double bpm, const Groove& groove) {
        ++cases;
        const int k = octave(g.bpm, bpm);
        pulse += k != 9;
        origin += std::abs(g.origin - p.origin) <= 0.02;
        const double scale = std::exp2(k == 9 ? 0 : -k);
        for (size_t i = 0; i < p.beats.size(); ++i) {
            const double found = (p.gestures[i].onset - g.origin) * g.bpm / 60 * scale;
            ++notes;
            placed += std::abs(std::remainder(found - p.beats[i], 4.0)) <= 0.125;
        }
        if (k != 0)
            return;
        ++exact;
        worstTempo = std::max(worstTempo, std::abs(g.bpm / bpm - 1));
        bars += g.bars == p.bars;
        feel += g.feel == groove.feel;
        if (groove.feel == Feel::Swing) {
            ++swingCases;
            swing += std::abs(g.swing - groove.swing) <= 0.03;
        }
    }
    void print(const char* label) const {
        std::printf("%-16s n=%3d pulse %5.1f%%  exact-octave %5.1f%%  origin %5.1f%%  | of exact: bars %5.1f%%  "
                    "feel %5.1f%%  swing %5.1f%%  worst tempo err %.2f%%  notes placed %5.1f%%\n",
                    label, cases, 100.0 * pulse / cases, 100.0 * exact / cases, 100.0 * origin / cases,
                    exact ? 100.0 * bars / exact : 0.0, exact ? 100.0 * feel / exact : 0.0,
                    swingCases ? 100.0 * swing / swingCases : 100.0, 100 * worstTempo, 100.0 * placed / notes);
    }
    Stats& operator+=(const Stats& o) {
        cases += o.cases, pulse += o.pulse, exact += o.exact, origin += o.origin, bars += o.bars, feel += o.feel;
        swing += o.swing, swingCases += o.swingCases, notes += o.notes, placed += o.placed;
        worstTempo = std::max(worstTempo, o.worstTempo);
        return *this;
    }
};

constexpr std::array kTempos{70.0, 85.0, 95.0, 105.0, 118.0, 128.0};

Stats sweep(const Groove& groove, Options base, int seeds = 4) {
    const auto finder = makeRhythmFinder();
    Stats stats;
    for (const double bpm : kTempos)
        for (const int bars : {1, 2, 4})
            for (int s = 0; s < seeds; ++s) {
                Options o = base;
                o.bpm = bpm;
                o.bars = bars;
                o.seed = static_cast<std::uint64_t>(s * 7919 + bars * 31 + static_cast<int>(bpm));
                o.start = 0.2 + 0.1 * s;
                const Performance p = perform(groove, o);
                stats.add(finder->find(p.gestures, p.duration, std::nullopt), p, bpm, groove);
            }
    return stats;
}

}

TEST_CASE("rhythm: evenly spaced onsets") {
    const auto finder = makeRhythmFinder();
    const auto gestures = test::gesturesAt(std::vector<double>{0.5, 1.0, 1.5, 2.0});
    const Grid g = finder->find(gestures, 3.0, std::nullopt);
    CHECK(g.bpm == Catch::Approx(120).epsilon(0.01));
    CHECK(g.origin == Catch::Approx(0.5).margin(0.01));
    CHECK(g.bars == 1);
    CHECK(g.feel == Feel::Straight);
    CHECK_FALSE(g.fromHost);
}

// Jitter of 15 ms standard deviation: about +-30 ms, loose amateur timing. Per groove so that one hard groove cannot
// hide behind easy ones; the aggregate pins the overall rate. Measured rates are in the [.report] test.
TEST_CASE("rhythm: synthetic grooves at realistic jitter") {
    Stats all;
    for (const Groove& groove : grooves()) {
        CAPTURE(groove.name);
        const Stats s = sweep(groove, {}, 3);
        CHECK(s.pulse >= s.cases * 90 / 100);
        CHECK(s.origin >= s.cases * 90 / 100);
        CHECK(s.bars >= s.exact * 95 / 100);
        CHECK(s.feel >= s.exact * 85 / 100);
        CHECK(s.swing >= s.swingCases * 85 / 100);
        all += s;
    }
    CHECK(all.pulse >= all.cases * 96 / 100);
    CHECK(all.origin >= all.cases * 95 / 100);
    CHECK(all.feel >= all.exact * 95 / 100);
    CHECK(all.placed >= all.notes * 97 / 100);
}

TEST_CASE("rhythm: fills, final crash and pickups") {
    for (const char* variant : {"fill", "crash", "pickup"}) {
        CAPTURE(variant);
        Options o;
        o.fill = variant[0] == 'f';
        o.crash = variant[0] == 'c';
        o.pickup = variant[0] == 'p';
        if (o.pickup)
            o.start = 0.8;
        Stats all;
        for (const Groove& groove : grooves())
            all += sweep(groove, o, 1);
        CHECK(all.pulse >= all.cases * 93 / 100);
        CHECK(all.origin >= all.cases * 93 / 100);
        CHECK(all.bars >= all.exact * 95 / 100);
        CHECK(all.placed >= all.notes * 93 / 100);
    }
}

TEST_CASE("rhythm: swing is the off-beat 8th position, 16ths stretched with it") {
    const auto finder = makeRhythmFinder();
    for (const double r : {0.6, 0.64}) {
        CAPTURE(r);
        const Groove groove{"swung 16ths", repeatBeat({{0, .9f}, {r / 2, .4f}, {r, .6f}, {(1 + r) / 2, .4f}}),
                            Feel::Swing, r};
        Options o;
        o.jitter = 0.01;
        const Performance p = perform(groove, o);
        const Grid g = finder->find(p.gestures, p.duration, std::nullopt);
        CHECK(g.bpm == Catch::Approx(100).epsilon(0.02));
        CHECK(g.feel == Feel::Swing);
        CHECK(g.swing == Catch::Approx(r).margin(0.02));
    }
    const Performance p = perform(swung(0.62), {});
    const Grid g = finder->find(p.gestures, p.duration, std::nullopt);
    CHECK(g.feel == Feel::Swing);
    CHECK(g.swing == Catch::Approx(0.62).margin(0.02));
}

TEST_CASE("rhythm: pickup") {
    const auto finder = makeRhythmFinder();
    Options o;
    o.pickup = true;
    o.start = 1.0;
    o.bpm = 96;
    const Performance p = perform(grooves()[0], o);
    const Grid g = finder->find(p.gestures, p.duration, std::nullopt);
    CHECK(g.bpm == Catch::Approx(96).epsilon(0.02));
    CHECK(g.origin == Catch::Approx(1.0).margin(0.02));
    CHECK(g.bars == 2);
}

TEST_CASE("rhythm: quarter-note pickup into an accent") {
    const auto finder = makeRhythmFinder();
    // Soft snare on 4, then the groove from a loud one.
    std::vector<double> onsets{0.4};
    std::vector<Gesture> gestures = test::gesturesAt(onsets, 0.1, 0.4f);
    for (int b = 0; b < 8; ++b)
        gestures.push_back({1.0 + 0.6 * b, 1.1 + 0.6 * b, b % 2 ? 0.8f : 1.0f, {}});
    const Grid g = finder->find(gestures, 6.0, std::nullopt);
    CHECK(g.bpm == Catch::Approx(100).epsilon(0.02));
    CHECK(g.origin == Catch::Approx(1.0).margin(0.02));
    CHECK(g.bars == 2);
}

TEST_CASE("rhythm: a roll counts once, at its onset") {
    const auto finder = makeRhythmFinder();
    auto gestures = test::gesturesAt(std::vector<double>{0.5, 1.1, 1.7, 2.3, 2.9, 3.5, 4.1, 4.7});
    gestures[3].pulses = {2.3, 2.34, 2.38, 2.42, 2.46, 2.5, 2.54};
    gestures[3].end = 2.58;
    const Grid g = finder->find(gestures, 5.5, std::nullopt);
    CHECK(g.bpm == Catch::Approx(100).epsilon(0.01));
    CHECK(g.origin == Catch::Approx(0.5).margin(0.01));
    CHECK(g.bars == 2);
}

TEST_CASE("rhythm: long take keeps the tempo precise") {
    const auto finder = makeRhythmFinder();
    Options o;
    o.bpm = 93;
    o.bars = 20;
    const Performance p = perform(grooves()[0], o);
    const Grid g = finder->find(p.gestures, p.duration, std::nullopt);
    CHECK(g.bpm == Catch::Approx(93).epsilon(0.002));
    CHECK(g.origin == Catch::Approx(o.start).margin(0.02));
    CHECK(g.bars == 20);
    CHECK(g.confidence > 0.3f);
}

TEST_CASE("rhythm: host timing") {
    const auto finder = makeRhythmFinder();
    const double bpm = 110, beat = 60 / bpm;
    const double beatAtStart = 6.5; // take starts half a beat before the bar line at beat 8 minus one beat
    const double barLine = (8 - beatAtStart) * beat;

    SECTION("bpm and bar line from the host, feel and bars measured") {
        Options o;
        o.bpm = bpm;
        o.start = barLine;
        o.bars = 2;
        const Performance p = perform(swung(0.62), o);
        const Grid g = finder->find(p.gestures, p.duration, HostTiming{bpm, beatAtStart});
        CHECK(g.fromHost);
        CHECK(g.bpm == Catch::Approx(bpm));
        CHECK(g.origin == Catch::Approx(barLine).margin(1e-9));
        CHECK(g.feel == Feel::Swing);
        CHECK(g.swing == Catch::Approx(0.62).margin(0.03));
        CHECK(g.bars == 2);
    }

    SECTION("host tempo wins over the performance") {
        auto gestures = test::gesturesAt(std::vector<double>{1.0, 1.5, 2.0, 2.5, 3.0, 3.5});
        const Grid g = finder->find(gestures, 4.0, HostTiming{90, 0});
        CHECK(g.bpm == Catch::Approx(90));
        const double originBeat = g.origin * 90 / 60;
        CHECK(std::remainder(originBeat, 4.0) == Catch::Approx(0).margin(1e-9));
        CHECK(g.origin <= 1.0);
    }

    SECTION("pickup in the bar before") {
        Options o;
        o.bpm = bpm;
        o.start = barLine + 4 * beat;
        o.pickup = true;
        const Performance p = perform(grooves()[0], o);
        const Grid g = finder->find(p.gestures, p.duration, HostTiming{bpm, beatAtStart});
        CHECK(g.origin == Catch::Approx(o.start).margin(1e-9));
    }

    SECTION("no gestures: bar line at or before the take") {
        const Grid g = finder->find({}, 2.0, HostTiming{100, 5});
        CHECK(g.fromHost);
        CHECK(g.origin == Catch::Approx(-0.6));
        CHECK(g.bars >= 1);
    }
}

TEST_CASE("rhythm: degenerate inputs") {
    const auto finder = makeRhythmFinder();

    SECTION("empty") {
        const Grid g = finder->find({}, 0, std::nullopt);
        CHECK(g.bpm == Catch::Approx(120));
        CHECK(g.bars == 1);
        CHECK(g.confidence == 0);
        CHECK_FALSE(g.fromHost);
    }

    SECTION("one onset") {
        const Grid g = finder->find(test::gesturesAt(std::vector<double>{0.7}), 2, std::nullopt);
        CHECK(g.bpm == Catch::Approx(120));
        CHECK(g.origin == Catch::Approx(0.7));
        CHECK(g.bars == 1);
        CHECK(g.confidence == 0);
    }

    SECTION("three onsets") {
        const Grid g = finder->find(test::gesturesAt(std::vector<double>{0.3, 0.9, 1.5}), 2, std::nullopt);
        CHECK(g.bpm == Catch::Approx(100));
        CHECK(g.origin == Catch::Approx(0.3));
        CHECK(g.bars == 1);
        CHECK(g.confidence == 0);
    }

    SECTION("simultaneous onsets") {
        const Grid g = finder->find(test::gesturesAt(std::vector<double>{1, 1, 1, 1, 1}), 2, std::nullopt);
        CHECK(std::isfinite(g.bpm));
        CHECK(g.bpm >= 60);
        CHECK(g.bpm <= 200);
        CHECK(g.bars >= 1);
    }

    SECTION("free time has low confidence") {
        test::Noise noise(3);
        std::vector<double> onsets;
        double t = 0.2;
        for (int i = 0; i < 16; ++i) {
            t += 0.15 + 0.5 * (noise.next() + 1) / 2;
            onsets.push_back(t);
        }
        const Grid free = finder->find(test::gesturesAt(onsets), t + 0.5, std::nullopt);
        Options o;
        const Performance p = perform(grooves()[0], o);
        const Grid steady = finder->find(p.gestures, p.duration, std::nullopt);
        CHECK(free.confidence < 0.3f);
        CHECK(steady.confidence > 0.5f);
        CHECK(free.bars >= 1);
    }
}

TEST_CASE("rhythm: accuracy report", "[.report]") {
    for (const double jitter : {0.010, 0.015, 0.020, 0.030}) {
        std::printf("jitter %.0f ms\n", jitter * 1000);
        for (const Groove& groove : grooves()) {
            Options o;
            o.jitter = jitter;
            sweep(groove, o).print(groove.name.c_str());
        }
    }
    for (const char* variant : {"fill", "crash", "pickup"}) {
        std::printf("%s, jitter 15 ms\n", variant);
        for (const Groove& groove : grooves()) {
            Options o;
            o.fill = variant[0] == 'f';
            o.crash = variant[0] == 'c';
            o.pickup = variant[0] == 'p';
            if (o.pickup)
                o.start = 0.8;
            sweep(groove, o).print(groove.name.c_str());
        }
    }
}
