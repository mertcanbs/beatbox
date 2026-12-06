#include "arrange/arranger.h"
#include "support/signals.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <set>

using namespace beatbox;

namespace {

struct Hit {
    double beat;
    int voice;
    float loudness = 1;
    double seconds = 0.05;
    std::vector<double> pulses = {}; // beats
};

Grid gridAt(double bpm, int bars = 1, Feel feel = Feel::Straight, float swing = 0.5f) {
    Grid grid;
    grid.bpm = bpm;
    grid.origin = 0.3;
    grid.bars = bars;
    grid.feel = feel;
    grid.swing = swing;
    return grid;
}

double secondsAt(const Grid& grid, double beat) { return grid.origin + beat * 60 / grid.bpm; }

Analysis analysisOf(const Grid& grid, std::vector<Hit> hits, int voices) {
    std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.beat < b.beat; });
    Analysis analysis;
    analysis.grid = grid;
    analysis.voices.resize(static_cast<size_t>(voices));
    for (const Hit& h : hits) {
        Gesture g{secondsAt(grid, h.beat), secondsAt(grid, h.beat) + h.seconds, h.loudness, {}};
        for (const double p : h.pulses)
            g.pulses.push_back(secondsAt(grid, p));
        analysis.voices[static_cast<size_t>(h.voice)].gestures.push_back(static_cast<int>(analysis.gestures.size()));
        analysis.gestures.push_back(g);
        analysis.descriptors.emplace_back();
    }
    return analysis;
}

Pattern run(const Analysis& a, std::vector<Drum> drums, float dial) {
    static const auto arranger = makeArranger();
    return arranger->arrange(a, a.grid, drums, dial);
}

bool near(double a, double b, double tolerance = 1e-6) { return std::abs(a - b) < tolerance; }

bool onGrid(double beat, double step) { return near(beat, std::round(beat / step) * step); }

std::vector<Note> of(const Pattern& p, Drum drum) {
    std::vector<Note> out;
    for (const Note& n : p.notes)
        if (n.drum == drum)
            out.push_back(n);
    return out;
}

void checkWellFormed(const Pattern& p) {
    CHECK(std::is_sorted(p.notes.begin(), p.notes.end(), [](const Note& a, const Note& b) { return a.beat < b.beat; }));
    for (const Note& n : p.notes) {
        CHECK(n.beat >= 0);
        CHECK(n.beat < p.bars * 4);
        CHECK(n.length > 0);
        CHECK(n.velocity >= 1);
        CHECK(n.velocity <= 127);
    }
}

// Kick on 1 and 3, snare on 2 and 4, hats on the off-beats: the hat drops out under kick and snare. Jittered.
std::vector<Hit> basicBeat(int bars, double jitter, std::uint64_t seed = 3) {
    test::Noise noise(seed);
    std::vector<Hit> hits;
    for (int b = 0; b < bars * 4; ++b) {
        hits.push_back({b + jitter * noise.gaussian(), b % 2, 0.9f});
        hits.push_back({b + 0.5 + jitter * noise.gaussian(), 2, 0.5f});
    }
    return hits;
}

const std::vector<Drum> kBasicDrums{Drum::Kick, Drum::Snare, Drum::ClosedHat};

}

TEST_CASE("literal keeps every hit where and as loud as it was played") {
    const Grid grid = gridAt(100, 2);
    std::vector<Hit> hits = basicBeat(2, 0.07);
    hits[3].loudness = 0.2f;
    const Analysis a = analysisOf(grid, hits, 3);
    const Pattern p = run(a, kBasicDrums, 0);
    CHECK(p.bpm == 100);
    CHECK(p.bars == 2);
    REQUIRE(p.notes.size() == a.gestures.size());
    checkWellFormed(p);
    for (const Note& n : p.notes) {
        const Gesture& g = a.gestures[static_cast<size_t>(n.gesture)];
        const double beat = (g.onset - grid.origin) * grid.bpm / 60;
        CHECK(n.beat == Catch::Approx(beat < 0 ? beat + 8 : beat).margin(1e-9));
        CHECK(n.velocity == std::lround(16 + g.loudness * 111));
    }
}

TEST_CASE("the middle lands on the grid, finer only where the playing is denser") {
    const Grid grid = gridAt(110, 1);
    test::Noise noise(5);
    std::vector<Hit> hits;
    for (const double b : {0.0, 1.0, 2.0, 3.0}) // sparse quarters
        hits.push_back({b + 0.06 * noise.gaussian(), 0});
    for (const double b : {0.5, 2.5}) // sloppy 8ths, nearer a 16th than their 8th
        hits.push_back({b + 0.14, 1});
    for (const double b : {3.25, 3.5, 3.75}) // a dense 16th run
        hits.push_back({b + 0.04 * noise.gaussian(), 2});
    const Analysis a = analysisOf(grid, hits, 3);
    const Pattern p = run(a, {Drum::Kick, Drum::Snare, Drum::TomHigh}, 0.5f);
    checkWellFormed(p);

    REQUIRE(p.notes.size() == hits.size());
    for (const Note& n : p.notes) {
        if (n.drum == Drum::TomHigh)
            CHECK(onGrid(n.beat, 0.25));
        else
            CHECK(onGrid(n.beat, 0.5));
    }
    std::set<double> toms;
    for (const Note& n : of(p, Drum::TomHigh))
        toms.insert(n.beat);
    CHECK(toms == std::set<double>{3.25, 3.5, 3.75});

    // A clearly placed 16th stays a 16th even when sparse.
    const Analysis b = analysisOf(grid, {{0, 0}, {0.76, 0}, {2, 1}}, 2);
    CHECK(run(b, {Drum::Kick, Drum::Snare}, 0.5f).notes[1].beat == Catch::Approx(0.75));
}

TEST_CASE("swing and triplet grids") {
    SECTION("swing moves the off-beat 8th") {
        const Grid grid = gridAt(96, 1, Feel::Swing, 0.62f);
        test::Noise noise(9);
        std::vector<Hit> hits;
        for (int b = 0; b < 4; ++b) {
            hits.push_back({b + 0.04 * noise.gaussian(), 0});
            hits.push_back({b + 0.62 + 0.04 * noise.gaussian(), 1});
        }
        const Pattern p = run(analysisOf(grid, hits, 2), {Drum::Kick, Drum::ClosedHat}, 0.5f);
        REQUIRE(p.notes.size() == 8);
        for (size_t i = 0; i < 8; ++i)
            CHECK(p.notes[i].beat == Catch::Approx(static_cast<double>(i / 2) + (i % 2 ? 0.62 : 0)).margin(1e-9));
    }
    SECTION("triplet") {
        const Grid grid = gridAt(90, 1, Feel::Triplet);
        test::Noise noise(11);
        std::vector<Hit> hits;
        for (int k = 0; k < 12; ++k)
            hits.push_back({k / 3.0 + 0.03 * noise.gaussian(), k % 3 == 0 ? 0 : 1});
        const Pattern p = run(analysisOf(grid, hits, 2), {Drum::Kick, Drum::ClosedHat}, 0.5f);
        REQUIRE(p.notes.size() == 12);
        for (size_t i = 0; i < 12; ++i)
            CHECK(p.notes[i].beat == Catch::Approx(static_cast<double>(i) / 3).margin(1e-9));
    }
}

TEST_CASE("rolls: a note per pulse at literal, an even crescendo at produced") {
    const Grid grid = gridAt(120, 1);
    const double pulse = 25.0 * 60 / 120; // 25 Hz in beats^-1
    std::vector<double> pulses;
    for (int k = 0; k < 9; ++k)
        pulses.push_back(1.03 + k / pulse + 0.005 * (k % 3));
    const Analysis a = analysisOf(grid, {{0, 0}, {1.03, 1, 0.7f, 0.4, pulses}, {3, 0}}, 2);
    const std::vector<Drum> drums{Drum::Kick, Drum::Snare};

    const auto literal = of(run(a, drums, 0), Drum::Snare);
    REQUIRE(literal.size() == pulses.size());
    for (size_t i = 0; i < pulses.size(); ++i) {
        CHECK(literal[i].beat == Catch::Approx(pulses[i]).margin(1e-9));
        CHECK(literal[i].gesture == 1);
    }

    const auto produced = of(run(a, drums, 1), Drum::Snare);
    // From 1 to the last pulse's 16th (1 + 8/12.5 = 1.64 -> 1.75) in 32nds: 62.5 ms strokes at 120 bpm.
    REQUIRE(produced.size() == 7);
    CHECK(produced.front().beat == Catch::Approx(1));
    CHECK(produced.back().beat == Catch::Approx(1.75));
    for (size_t i = 1; i < produced.size(); ++i) {
        CHECK(produced[i].beat - produced[i - 1].beat == Catch::Approx(0.125));
        CHECK(produced[i].velocity > produced[i - 1].velocity);
        CHECK(produced[i].gesture == 1);
        CHECK(produced[i].voice == 1);
    }
    CHECK(produced.front().velocity < produced.back().velocity / 2 + 10);

    // At a slow tempo the strokes are 32nds still, at a fast one 16ths: never faster than a drummer.
    const Grid fast = gridAt(200, 1);
    std::vector<double> fastPulses;
    for (int k = 0; k < 9; ++k)
        fastPulses.push_back(1 + k * 0.04 * 200 / 60);
    const auto quick = of(run(analysisOf(fast, {{1, 0, 1, 0.4, fastPulses}}, 1), {Drum::Snare}, 1), Drum::Snare);
    REQUIRE(quick.size() >= 2);
    for (size_t i = 1; i < quick.size(); ++i)
        CHECK(quick[i].beat - quick[i - 1].beat == Catch::Approx(0.25));
}

TEST_CASE("two close onsets of one voice become a flam") {
    const Grid grid = gridAt(120, 1);
    const double gap = 0.03 * 2; // 30 ms in beats
    const Analysis a = analysisOf(grid, {{0, 0}, {2.03 - gap, 1, 0.6f}, {2.03, 1, 1}}, 2);
    const std::vector<Drum> drums{Drum::Kick, Drum::Snare};
    CHECK(of(run(a, drums, 0), Drum::Snare).size() == 2);
    const auto snare = of(run(a, drums, 1), Drum::Snare);
    REQUIRE(snare.size() == 2);
    CHECK(snare[1].beat == Catch::Approx(2));
    CHECK(snare[0].beat == Catch::Approx(2 - 0.025 * 2));
    CHECK(snare[0].velocity < snare[1].velocity);
    CHECK(snare[0].gesture == 1);
    CHECK(snare[1].gesture == 2);
}

TEST_CASE("double triggers fade out and are gone from the middle") {
    const Grid grid = gridAt(120, 1);
    const Analysis a = analysisOf(grid, {{0, 0}, {1, 0, 1}, {1.08, 0, 0.3f}, {2, 0}, {3, 0}}, 1);
    const std::vector<Drum> drums{Drum::Kick};
    const auto literal = run(a, drums, 0);
    CHECK(literal.notes.size() == 5);
    const auto fading = run(a, drums, 0.35f);
    REQUIRE(fading.notes.size() == 5);
    CHECK(fading.notes[2].velocity < literal.notes[2].velocity);
    for (const float dial : {0.5f, 0.75f, 1.0f}) {
        const auto p = run(a, drums, dial);
        CHECK(std::count_if(p.notes.begin(), p.notes.end(), [](const Note& n) { return n.voice >= 0; }) == 4);
        for (const Note& n : p.notes)
            CHECK(n.gesture != 2);
    }
}

TEST_CASE("implied hats fill the gaps under kick and snare near produced") {
    const Grid grid = gridAt(100, 2);
    const Analysis a = analysisOf(grid, basicBeat(2, 0.05), 3);
    for (const float dial : {0.0f, 0.5f, 0.75f})
        for (const Note& n : run(a, kBasicDrums, dial).notes)
            CHECK(n.voice >= 0);

    const Pattern p = run(a, kBasicDrums, 1);
    checkWellFormed(p);
    const auto hats = of(p, Drum::ClosedHat);
    REQUIRE(hats.size() == 16);
    std::set<double> beats;
    int implied = 0;
    for (const Note& n : hats) {
        beats.insert(n.beat);
        CHECK(onGrid(n.beat, 0.5));
        if (n.voice < 0) {
            CHECK(n.gesture == -1);
            CHECK(onGrid(n.beat, 1));
            ++implied;
        }
    }
    CHECK(beats.size() == 16);
    CHECK(implied == 8);

    // Too sparse a hat to be a pattern with drop-outs: left alone.
    std::vector<Hit> sparse;
    for (int b = 0; b < 8; ++b)
        sparse.push_back({static_cast<double>(b), b % 2});
    sparse.push_back({0.5, 2});
    sparse.push_back({4.5, 2});
    sparse.push_back({6.5, 2});
    for (const Note& n : run(analysisOf(grid, sparse, 3), kBasicDrums, 1).notes)
        CHECK(n.voice >= 0);
}

TEST_CASE("steady hats when there is no hat at all, only at the top of the dial") {
    std::vector<Hit> hits;
    for (int b = 0; b < 4; ++b)
        hits.push_back({static_cast<double>(b), b % 2});
    const std::vector<Drum> drums{Drum::Kick, Drum::Snare};

    const Analysis a = analysisOf(gridAt(120, 1), hits, 2);
    CHECK(of(run(a, drums, 0.8f), Drum::ClosedHat).empty());
    const auto eighths = of(run(a, drums, 1), Drum::ClosedHat);
    REQUIRE(eighths.size() == 8);
    for (size_t i = 0; i < 8; ++i) {
        CHECK(eighths[i].beat == Catch::Approx(0.5 * static_cast<double>(i)));
        CHECK(eighths[i].voice == -1);
    }
    CHECK(eighths[0].velocity > eighths[1].velocity); // accent on the beat

    CHECK(of(run(analysisOf(gridAt(70, 1), hits, 2), drums, 1), Drum::ClosedHat).size() == 16);
    const auto swung = of(run(analysisOf(gridAt(120, 1, Feel::Swing, 0.6f), hits, 2), drums, 1), Drum::ClosedHat);
    REQUIRE(swung.size() == 8);
    CHECK(swung[1].beat == Catch::Approx(0.6));
    const auto triplets = of(run(analysisOf(gridAt(120, 1, Feel::Triplet), hits, 2), drums, 1), Drum::ClosedHat);
    CHECK(triplets.size() == 12);

    // An open hat counts as a hat: no steady closed hats under it.
    hits.push_back({1.5, 2, 0.5f, 0.3});
    for (const Note& n : run(analysisOf(gridAt(120, 1), hits, 3), {Drum::Kick, Drum::Snare, Drum::OpenHat}, 1).notes)
        CHECK(n.voice >= 0);
}

TEST_CASE("the loop: wrapped, dropped, merged, sorted") {
    const Grid grid = gridAt(120, 1);
    const Analysis a =
        analysisOf(grid, {{-0.15, 0}, {-1.5, 0}, {1, 0}, {1.02, 1}, {2, 1}, {3.9, 1}, {4.1, 0}, {5, 0}}, 2);
    const std::vector<Drum> drums{Drum::Kick, Drum::Kick};
    const Pattern literal = run(a, drums, 0);
    checkWellFormed(literal);
    REQUIRE(literal.notes.size() == 6);
    CHECK(literal.notes.front().beat == Catch::Approx(0.1));
    CHECK(literal.notes.back().beat == Catch::Approx(3.9));
    CHECK(literal.notes[4].beat == Catch::Approx(3.85));

    const Pattern produced = run(a, drums, 0.5f);
    checkWellFormed(produced);
    // -0.15 and 4.1 both land on the downbeat; 1 and 1.02 merge; 3.9 lands on 4 and wraps to 0 too.
    std::vector<double> beats;
    for (const Note& n : produced.notes)
        beats.push_back(n.beat);

    CHECK(beats == std::vector<double>{0, 1, 2});
    CHECK(produced.notes[0].length <= 1);
}

TEST_CASE("open hat and crash carry the gesture's length, other drums are short") {
    const Grid grid = gridAt(120, 1);
    const Analysis a = analysisOf(grid, {{0, 0, 1, 0.6}, {0, 1}, {1, 2, 1, 0.4}, {2, 3}, {3, 2, 1, 0.1}}, 4);
    const Pattern p = run(a, {Drum::Crash, Drum::Kick, Drum::OpenHat, Drum::ClosedHat}, 0.5f);
    for (const Note& n : p.notes) {
        if (n.drum == Drum::Crash)
            CHECK(n.length == Catch::Approx(1.2));
        if (n.drum == Drum::Kick)
            CHECK(n.length == Catch::Approx(0.25));
        if (n.drum == Drum::OpenHat && near(n.beat, 1))
            CHECK(n.length == Catch::Approx(0.8));
        if (n.drum == Drum::OpenHat && near(n.beat, 3))
            CHECK(n.length == Catch::Approx(0.25));
    }
    // A closed hat chokes an open one; a long note ends before its own drum's next hit.
    const Pattern choke =
        run(analysisOf(grid, {{0, 0, 1, 1.0}, {0.5, 1}, {1, 0, 1, 1.0}}, 2), {Drum::OpenHat, Drum::ClosedHat}, 0.5f);
    REQUIRE(choke.notes.size() == 3);
    CHECK(choke.notes[0].length == Catch::Approx(0.5));
    CHECK(choke.notes[2].length == Catch::Approx(2.0));
}

TEST_CASE("produced dynamics: evened per drum, accents on strong beats, ghost snares kept") {
    const Grid grid = gridAt(100, 1);
    const Analysis a =
        analysisOf(grid, {{0, 0, 0.9f}, {1, 1, 0.8f}, {1.75, 1, 0.2f}, {2, 0, 0.6f}, {2.5, 0, 0.75f}, {3, 1, 1.0f}}, 2);
    const std::vector<Drum> drums{Drum::Kick, Drum::Snare};
    const Pattern literal = run(a, drums, 0);
    const Pattern p = run(a, drums, 1);
    std::map<double, int> v;
    for (const Note& n : p.notes)
        if (n.voice >= 0)
            v[n.beat] = n.velocity;
    CHECK(v[0] > v[2]);                // downbeat accent
    CHECK(v[2] > v[2.5]);              // beat over off-beat
    CHECK(std::abs(v[1] - v[3]) <= 1); // snares evened
    CHECK(v[1.75] < 50);               // ghost kept
    CHECK(v[1.75] < literal.notes[2].velocity + 30);
    CHECK(v[1] > 90);
}

TEST_CASE("a dial sweep changes the pattern smoothly and monotonically") {
    const Grid grid = gridAt(96, 2);
    std::vector<Hit> hits = basicBeat(2, 0.06, 21);
    hits.push_back({hits[6].beat + 0.06, 1, 0.3f});  // double trigger of the snare on 3
    hits.push_back({hits[10].beat - 0.04, 1, 0.5f}); // flam into the snare on 5
    std::vector<double> pulses;
    for (int k = 0; k < 8; ++k)
        pulses.push_back(6.52 + k * 0.064);
    hits.push_back({6.52, 3, 0.8f, 0.4, pulses}); // a roll on a tom
    const Analysis a = analysisOf(grid, hits, 4);
    const std::vector<Drum> drums{Drum::Kick, Drum::Snare, Drum::ClosedHat, Drum::TomMid};

    const auto single = [](const Pattern& p) { // gesture -> its note, for gestures with exactly one note
        std::map<int, Note> notes;
        std::map<int, int> count;
        for (const Note& n : p.notes)
            if (n.gesture >= 0 && ++count[n.gesture] == 1)
                notes[n.gesture] = n;
        for (const auto& [g, c] : count)
            if (c > 1)
                notes.erase(g);
        return notes;
    };
    const auto apart = [&](double x, double y) { // around the loop
        const double d = std::abs(x - y);
        return std::min(d, grid.bars * 4 - d);
    };
    const std::map<int, Note> settled = single(run(a, drums, 1));

    std::map<int, int> toggles; // per gesture: how often it appeared or disappeared
    std::map<int, bool> present;
    std::map<int, Note> previous;
    double previousError = 1e9;
    size_t previousImplied = 0;
    for (int step = 0; step <= 200; ++step) {
        const float dial = static_cast<float>(step) / 200;
        const Pattern p = run(a, drums, dial);
        checkWellFormed(p);
        const Pattern again = run(a, drums, dial);
        REQUIRE(again.notes.size() == p.notes.size());
        for (size_t i = 0; i < p.notes.size(); ++i)
            CHECK(again.notes[i].beat == p.notes[i].beat);

        std::set<int> sounding;
        size_t implied = 0;
        for (const Note& n : p.notes) {
            if (n.gesture < 0)
                ++implied;
            else
                sounding.insert(n.gesture);
        }
        CHECK(implied >= previousImplied);
        previousImplied = implied;
        for (int g = 0; g < static_cast<int>(a.gestures.size()); ++g) {
            const bool now = sounding.count(g) > 0;
            if (step > 0 && now != present[g])
                ++toggles[g];
            present[g] = now;
        }

        // Every single-note hit only ever moves toward where it ends up, in small steps.
        double error = 0;
        for (const auto& [g, n] : single(p)) {
            const auto end = settled.find(g);
            if (end == settled.end())
                continue;
            error += apart(n.beat, end->second.beat);
            const auto it = previous.find(g);
            if (it != previous.end()) {
                CHECK(apart(n.beat, it->second.beat) < 0.02);
                CHECK(std::abs(n.velocity - it->second.velocity) <= 4);
            }
            previous[g] = n;
        }
        CHECK(error <= previousError + 1e-9);
        previousError = error;
    }
    for (const auto& [g, t] : toggles)
        CHECK(t <= 1);
    CHECK(toggles.size() == 1); // the double trigger
    CHECK(previousError < 1e-9);
    CHECK(previousImplied > 0);
}

TEST_CASE("arranging a typical take is fast") {
    const Grid grid = gridAt(100, 8);
    std::vector<Hit> hits = basicBeat(8, 0.05);
    const Analysis a = analysisOf(grid, hits, 3);
    const auto arranger = makeArranger();
    const int runs = 200;
    size_t notes = 0;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < runs; ++i)
        notes += arranger->arrange(a, grid, kBasicDrums, static_cast<float>(i) / runs).notes.size();
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
    CHECK(notes > 0);
    CHECK(elapsed.count() / runs < 1e-3);
}
