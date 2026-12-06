#include "support/signals.h"

#include <beatbox/engine.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>

using namespace beatbox;

namespace {

class FixedSegmenter final : public Segmenter {
public:
    std::vector<Gesture> segment(std::span<const float> audio) const override {
        audioSize = audio.size();
        return test::gesturesAt(std::vector<double>{0.5, 1.0, 1.5});
    }
    mutable size_t audioSize = 0;
};

class TwoVoiceGrouper final : public Grouper {
public:
    std::vector<Voice> group(std::span<const Descriptor> descriptors) const override {
        Voice a, b;
        for (size_t i = 0; i < descriptors.size(); ++i)
            (i == 1 ? b : a).gestures.push_back(static_cast<int>(i));
        b.exemplar = 1;
        return {a, b};
    }
};

class KickInterpreter final : public Interpreter {
public:
    std::vector<Drum> interpret(const Analysis& analysis, const Grid& grid, const ArrangeSettings&, const Profile&,
                                const ContextPrior&) const override {
        seen = grid;
        return std::vector<Drum>(analysis.voices.size(), Drum::Kick);
    }
    mutable Grid seen;
};

}

TEST_CASE("four bursts in, four notes out") {
    const auto burst = test::noiseBurst(4000, 0.08);
    test::TakeBuilder builder(3.0);
    builder.noiseFloor(-60);
    for (const double t : {0.5, 1.0, 1.5, 2.0})
        builder.add(t, burst);

    const Engine engine;
    const Analysis analysis = engine.analyze(builder.take());
    REQUIRE(analysis.gestures.size() == 4);
    CHECK(analysis.descriptors.size() == 4);
    CHECK(analysis.duration == Catch::Approx(3.0));
    for (size_t i = 0; i < 4; ++i)
        CHECK(analysis.gestures[i].onset == Catch::Approx(builder.onsets()[i]).margin(0.02));

    ArrangeSettings settings;
    settings.dial = 0;
    const Pattern pattern = engine.arrange(analysis, settings, Profile{});
    REQUIRE(pattern.notes.size() == 4);
    CHECK(pattern.voiceDrums.size() == analysis.voices.size());
    std::set<int> gestures;
    for (const Note& n : pattern.notes) {
        CHECK(n.beat >= 0);
        CHECK(n.beat < pattern.bars * 4);
        CHECK(n.velocity >= 1);
        CHECK(n.velocity <= 127);
        CHECK(n.voice >= 0);
        gestures.insert(n.gesture);
    }
    CHECK(gestures.size() == 4);
    CHECK(std::is_sorted(pattern.notes.begin(), pattern.notes.end(),
                         [](const Note& a, const Note& b) { return a.beat < b.beat; }));
    const double step = pattern.notes[1].beat - pattern.notes[0].beat;
    CHECK(step > 0);
    for (size_t i = 2; i < 4; ++i)
        CHECK(pattern.notes[i].beat - pattern.notes[i - 1].beat == Catch::Approx(step).margin(0.1));
}

TEST_CASE("engine resamples the take before segmenting") {
    auto segmenter = std::make_shared<FixedSegmenter>();
    const Engine engine(Stages{.segmenter = segmenter});
    const Analysis analysis = engine.analyze({std::vector<float>(48000, 0.0f), 48000});
    CHECK(segmenter->audioSize == 44100);
    CHECK(analysis.duration == Catch::Approx(1.0));
    CHECK(analysis.gestures.size() == 3);
    CHECK(analysis.descriptors.size() == 3);
}

TEST_CASE("engine enforces overrides and applies the tempo shift") {
    auto interpreter = std::make_shared<KickInterpreter>();
    const Engine engine(Stages{.segmenter = std::make_shared<FixedSegmenter>(),
                               .grouper = std::make_shared<TwoVoiceGrouper>(),
                               .interpreter = interpreter});
    const Analysis analysis = engine.analyze({std::vector<float>(44100 * 2, 0.0f), kAnalysisRate});
    REQUIRE(analysis.voices.size() == 2);

    ArrangeSettings settings;
    settings.overrides = {std::nullopt, Drum::Crash};
    Pattern pattern = engine.arrange(analysis, settings, Profile{});
    REQUIRE(pattern.voiceDrums.size() == 2);
    CHECK(pattern.voiceDrums[0] == Drum::Kick);
    CHECK(pattern.voiceDrums[1] == Drum::Crash);
    for (const Note& n : pattern.notes)
        CHECK(n.drum == (n.voice == 1 ? Drum::Crash : Drum::Kick));

    settings.tempoShift = 1;
    pattern = engine.arrange(analysis, settings, Profile{});
    CHECK(interpreter->seen.bpm == Catch::Approx(analysis.grid.bpm * 2));
    CHECK(interpreter->seen.bars == analysis.grid.bars * 2);
    CHECK(pattern.bpm == Catch::Approx(analysis.grid.bpm * 2));

    settings.tempoShift = -1;
    pattern = engine.arrange(analysis, settings, Profile{});
    CHECK(interpreter->seen.bpm == Catch::Approx(analysis.grid.bpm / 2));
    CHECK(pattern.bars >= 1);
}

TEST_CASE("engine passes host timing to the rhythm finder") {
    const Engine engine;
    const Analysis analysis = engine.analyze({std::vector<float>(44100, 0.0f), kAnalysisRate}, HostTiming{100, 5});
    CHECK(analysis.grid.fromHost);
    CHECK(analysis.grid.bpm == Catch::Approx(100));
    const double originBeat = 5 + analysis.grid.origin * 100 / 60; // host beat of the grid's first downbeat
    CHECK(std::remainder(originBeat, 4.0) == Catch::Approx(0).margin(1e-6));
}

TEST_CASE("empty take") {
    const Engine engine;
    for (const Take& take : {Take{}, Take{{}, 48000}, Take{std::vector<float>(100, 0.0f), 0}}) {
        const Analysis analysis = engine.analyze(take);
        CHECK(analysis.gestures.empty());
        CHECK(analysis.voices.empty());
        const Pattern pattern = engine.arrange(analysis, {}, Profile{});
        CHECK(pattern.notes.empty());
        CHECK(pattern.voiceDrums.empty());
        CHECK(pattern.bars >= 1);
    }
}

TEST_CASE("silence gives no notes") {
    const Engine engine;
    const Analysis analysis = engine.analyze(test::TakeBuilder(2.0).noiseFloor(-70).take());
    CHECK(analysis.gestures.empty());
    CHECK(engine.arrange(analysis, {}, Profile{}).notes.empty());
}
