#include "plugin/support/harness.h"

#include "processor/parameters.h"
#include "support/signals.h"

#include <beatbox/engine.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <memory>
#include <thread>

using namespace beatbox;
using test::PluginHarness;
using test::waitFor;
using State = Session::State;

namespace {

class CountingSegmenter final : public Segmenter {
public:
    std::vector<Gesture> segment(std::span<const float> audio) const override {
        ++calls;
        return inner->segment(audio);
    }
    std::shared_ptr<const Segmenter> inner = makeSegmenter();
    mutable std::atomic<int> calls{0};
};

// The default arranger, held at a gate so a test can pile up changes while the worker is busy.
class GatedArranger final : public Arranger {
public:
    GatedArranger() { gate.signal(); }
    Pattern arrange(const Analysis& analysis, const Grid& grid, std::span<const Drum> voiceDrums,
                    float dial) const override {
        ++calls;
        entered.signal();
        gate.wait();
        return inner->arrange(analysis, grid, voiceDrums, dial);
    }
    std::shared_ptr<const Arranger> inner = makeArranger();
    mutable std::atomic<int> calls{0};
    mutable juce::WaitableEvent entered;
    mutable juce::WaitableEvent gate{true}; // manual reset, open
};

std::shared_ptr<const Snapshot> recordClearTake(PluginHarness& h) {
    h.record(test::clearTake(h.sampleRate()));
    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
    auto snap = h.session().snapshot();
    REQUIRE(snap != nullptr);
    return snap;
}

float peak(const std::vector<float>& audio) {
    float p = 0;
    for (const float s : audio)
        p = std::max(p, std::abs(s));
    return p;
}

juce::File writeWav(const juce::File& file, double rate, const std::vector<float>& left,
                    const std::vector<float>& right) {
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream>(file);
    auto writer = juce::WavAudioFormat().createWriterFor(
        stream, juce::AudioFormatWriterOptions{}.withSampleRate(rate).withNumChannels(2).withBitsPerSample(24));
    REQUIRE(writer != nullptr);
    const float* channels[] = {left.data(), right.data()};
    REQUIRE(writer->writeFromFloatArrays(channels, 2, static_cast<int>(left.size())));
    return file;
}

}

TEST_CASE("a recorded take with clear sounds ends Ready with a pattern") {
    PluginHarness h;
    CHECK(h.session().state() == State::Empty);
    CHECK(h.session().snapshot() == nullptr);

    const auto take = test::clearTake(h.sampleRate());
    h.session().startRecording();
    CHECK(h.session().state() == State::Recording);
    h.play(take);
    CHECK(h.session().recordedSeconds() == Catch::Approx(3.0));
    CHECK(h.session().inputLevel() > 0.5f);
    h.session().stopRecording();
    h.playSilence(0.1);

    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
    const auto snap = h.session().snapshot();
    REQUIRE(snap != nullptr);
    CHECK(snap->take->sampleRate == Catch::Approx(48000));
    CHECK(snap->take->samples == take);
    CHECK_FALSE(snap->host.has_value());
    CHECK_FALSE(snap->analysis->voices.empty());
    CHECK_FALSE(snap->pattern.notes.empty());
    CHECK(snap->revision > 0);
    CHECK(h.allocations() == 0);
}

TEST_CASE("setting changes re-arrange without re-analysing") {
    auto segmenter = std::make_shared<CountingSegmenter>();
    PluginHarness h(48000, Engine(Stages{.segmenter = segmenter}));
    const auto first = recordClearTake(h);
    CHECK(segmenter->calls == 1);

    h.setParameter(param::dial, 0.9f);
    REQUIRE(waitFor([&] { return h.session().snapshot()->revision > first->revision; }));
    const auto dialled = h.session().snapshot();
    CHECK(dialled->settings.dial == Catch::Approx(0.9f));
    CHECK(dialled->analysis == first->analysis);
    CHECK(dialled->take == first->take);

    h.session().setTempoShift(1);
    REQUIRE(waitFor([&] { return h.session().snapshot()->settings.tempoShift == 1; }));
    CHECK(h.session().snapshot()->pattern.bpm == Catch::Approx(dialled->pattern.bpm * 2));

    h.session().setVoiceDrum(0, Drum::Crash);
    REQUIRE(waitFor([&] { return h.session().snapshot()->pattern.voiceDrums.at(0) == Drum::Crash; }));
    const auto last = h.session().snapshot();
    CHECK(last->settings.tempoShift == 1);
    CHECK(last->analysis == first->analysis);
    CHECK(segmenter->calls == 1);
    CHECK(h.session().state() == State::Ready);

    // The audio thread picks the new snapshots up without allocating or freeing.
    h.playSilence(0.1);
    CHECK(h.allocations() == 0);

    // A new take starts from fresh settings.
    const auto second = recordClearTake(h);
    CHECK(second->analysis != first->analysis);
    CHECK(second->settings.tempoShift == 0);
    CHECK(second->settings.overrides.empty());
    CHECK(segmenter->calls == 2);
}

TEST_CASE("rapid setting changes coalesce and the latest wins") {
    auto arranger = std::make_shared<GatedArranger>();
    PluginHarness h(48000, Engine(Stages{.arranger = arranger}));
    const auto first = recordClearTake(h);
    REQUIRE(arranger->calls == 1);

    arranger->entered.reset();
    arranger->gate.reset();
    h.session().setTempoShift(1);
    REQUIRE(arranger->entered.wait(10000));
    for (int i = 0; i < 20; ++i) {
        h.session().setTempoShift(i % 2 == 0 ? 0 : 1);
        h.setParameter(param::dial, static_cast<float>(i) / 20);
    }
    h.session().setTempoShift(-1);
    h.setParameter(param::dial, 0.25f);
    arranger->gate.signal();

    REQUIRE(waitFor([&] {
        const auto s = h.session().snapshot();
        return s->settings.tempoShift == -1 && s->settings.dial == Catch::Approx(0.25f);
    }));
    std::this_thread::sleep_for(Worker::kPollInterval * 5);
    CHECK(arranger->calls == 3); // the first take, the change it was busy with, then all the rest at once
    CHECK(h.session().snapshot()->revision == first->revision + 2);
}

TEST_CASE("an imported file follows the recording path") {
    PluginHarness h;
    const juce::TemporaryFile temp(".wav");
    const auto take = test::clearTake(44100);
    std::vector<float> half(take.size());
    std::transform(take.begin(), take.end(), half.begin(), [](float s) { return s * 0.5f; });
    writeWav(temp.getFile(), 44100, take, half);

    h.session().importFile(temp.getFile());
    CHECK(h.session().state() == State::Analysing);
    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
    const auto snap = h.session().snapshot();
    REQUIRE(snap != nullptr);
    CHECK(snap->take->sampleRate == Catch::Approx(44100));
    REQUIRE(snap->take->samples.size() == take.size());
    for (size_t i = 0; i < take.size(); i += 997)
        CHECK(snap->take->samples[i] == Catch::Approx(take[i] * 0.75f).margin(1e-4));
    CHECK_FALSE(snap->pattern.notes.empty());
}

TEST_CASE("an imported file is cut to 60 s") {
    PluginHarness h;
    const juce::TemporaryFile temp(".wav");
    const std::vector<float> silence(static_cast<size_t>(61 * 8000));
    writeWav(temp.getFile(), 8000, silence, silence);
    h.session().importFile(temp.getFile());
    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
    CHECK(h.session().snapshot()->take->samples.size() == 60 * 8000);
}

TEST_CASE("an unreadable file returns to where it was") {
    PluginHarness h;
    const juce::TemporaryFile temp(".wav");
    REQUIRE(temp.getFile().replaceWithText("not audio"));
    h.session().importFile(temp.getFile());
    REQUIRE(waitFor([&] { return h.session().state() == State::Empty; }));
    CHECK(h.session().snapshot() == nullptr);
}

TEST_CASE("recording stops by itself at 60 s") {
    PluginHarness h(44100);
    h.session().startRecording();
    h.playSilence(61);
    CHECK(h.session().recordedSeconds() == Catch::Approx(60.0));
    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
    CHECK(h.session().snapshot()->take->samples.size() == 60 * 44100);
    CHECK(h.allocations() == 0);
}

TEST_CASE("a stop before the audio thread saw the start returns to Empty") {
    PluginHarness h;
    h.session().startRecording();
    h.session().stopRecording();
    h.playSilence(0.05);
    REQUIRE(waitFor([&] { return h.session().state() == State::Empty; }));
    CHECK(h.session().snapshot() == nullptr);
}

TEST_CASE("a stop with no audio flowing returns to where it was") {
    PluginHarness h;
    h.session().startRecording();
    h.session().stopRecording();
    REQUIRE(waitFor([&] { return h.session().state() == State::Empty; }, 5));
    // Audio that comes back later does not start the abandoned take.
    h.playSilence(0.1);
    CHECK(h.session().state() == State::Empty);

    recordClearTake(h);
    h.session().startRecording();
    h.play(test::clearTake(h.sampleRate()));
    h.session().stopRecording(); // the device stops mid-take: the stop is never seen
    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }, 5));
    const auto before = h.session().snapshot();
    h.playSilence(0.05); // back again: the take begun ends and is analysed
    REQUIRE(waitFor([&] { return h.session().snapshot() != before && h.session().state() == State::Ready; }));
    CHECK(h.allocations() == 0);
}

TEST_CASE("a sample rate change mid-take hands the take over") {
    PluginHarness h;
    const auto take = test::clearTake(h.sampleRate());
    h.session().startRecording();
    h.play(take);
    h.processor().prepareToPlay(44100, PluginHarness::kBlock);
    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
    CHECK(h.session().snapshot()->take->samples == take);
    CHECK(h.session().snapshot()->take->sampleRate == Catch::Approx(48000));
}

TEST_CASE("audition plays the voice's own sound over the passed-through input") {
    PluginHarness h;
    h.setParameter(param::preview, 0);
    recordClearTake(h);
    CHECK(peak(h.playSilence(0.3)) <= 0.0f);
    h.session().auditionVoice(0);
    const float level = peak(h.playSilence(0.5));
    CHECK(level > 0.1f);
    CHECK(level < 1.1f); // the sound plus the take's noise floor
    CHECK(peak(h.playSilence(0.3)) <= 0.0f);
    CHECK(h.allocations() == 0);
}

TEST_CASE("input passes through unchanged") {
    PluginHarness h;
    const auto take = test::clearTake(h.sampleRate());
    CHECK(h.play(take) == take);
    h.session().startRecording();
    CHECK(h.play(take) == take);
}
