#include "plugin/support/harness.h"

#include "processor/parameters.h"
#include "processor/saved.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <random>
#include <thread>

using namespace beatbox;
using test::PluginHarness;
using test::waitFor;
using State = Session::State;

namespace {

juce::MemoryBlock stateOf(Processor& p) {
    juce::MemoryBlock block;
    p.getStateInformation(block);
    return block;
}

void restore(Processor& p, const juce::MemoryBlock& block) {
    p.setStateInformation(block.getData(), static_cast<int>(block.getSize()));
}

bool settled(Session& s) { return s.state() == State::Ready || s.state() == State::Empty; }

void requireSamePattern(const Pattern& a, const Pattern& b) {
    CHECK(a.bpm == Catch::Approx(b.bpm));
    CHECK(a.bars == b.bars);
    CHECK(a.voiceDrums == b.voiceDrums);
    REQUIRE(a.notes.size() == b.notes.size());
    for (size_t i = 0; i < a.notes.size(); ++i) {
        const Note& x = a.notes[i];
        const Note& y = b.notes[i];
        CHECK(x.beat == Catch::Approx(y.beat).margin(1e-9));
        CHECK(x.length == Catch::Approx(y.length).margin(1e-9));
        CHECK(x.drum == y.drum);
        CHECK(x.velocity == y.velocity);
        CHECK(x.voice == y.voice);
    }
}

// A Ready session with a reassigned lane, a tempo shift, a moved dial and looping off.
juce::MemoryBlock arrangedState(PluginHarness& h) {
    h.record(test::clearTake(h.sampleRate()));
    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
    h.setParameter(param::dial, 0.3f);
    h.session().setTempoShift(1);
    h.session().setVoiceDrum(0, Drum::Crash);
    REQUIRE(waitFor([&] {
        const auto s = h.session().snapshot();
        return s->settings.tempoShift == 1 && s->pattern.voiceDrums.at(0) == Drum::Crash
               && s->settings.dial == Catch::Approx(0.3f);
    }));
    h.session().setLooping(false);
    return stateOf(h.processor());
}

}

TEST_CASE("state round trip restores the take, its settings and the same pattern") {
    PluginHarness a;
    const auto saved = arrangedState(a);
    const auto original = a.session().snapshot();

    PluginHarness b;
    b.session().setLooping(true);
    restore(b.processor(), saved);
    CHECK(b.session().state() == State::Analysing);
    // Saved again before the worker is done, nothing is lost.
    CHECK(stateOf(b.processor()) == saved);

    REQUIRE(waitFor([&] { return b.session().state() == State::Ready; }));
    const auto restored = b.session().snapshot();
    REQUIRE(restored != nullptr);
    CHECK_FALSE(b.session().isLooping());
    CHECK(restored->settings.tempoShift == 1);
    CHECK(restored->settings.dial == Catch::Approx(0.3f));
    REQUIRE_FALSE(restored->settings.overrides.empty());
    CHECK(restored->settings.overrides[0] == Drum::Crash);
    CHECK(restored->take->sampleRate == Catch::Approx(original->take->sampleRate));
    REQUIRE(restored->take->samples.size() == original->take->samples.size());
    for (size_t i = 0; i < original->take->samples.size(); ++i)
        REQUIRE(restored->take->samples[i] == Catch::Approx(original->take->samples[i]).margin(1e-6));
    requireSamePattern(restored->pattern, original->pattern);
    CHECK(stateOf(b.processor()) == saved); // the take is not encoded again

    b.playSilence(0.5);
    CHECK(b.allocations() == 0);
}

TEST_CASE("a restored take loops when it was saved looping") {
    PluginHarness a;
    a.record(test::clearTake(a.sampleRate()));
    REQUIRE(waitFor([&] { return a.session().state() == State::Ready; }));
    REQUIRE(a.session().isLooping());

    PluginHarness b;
    restore(b.processor(), stateOf(a.processor()));
    REQUIRE(waitFor([&] { return b.session().state() == State::Ready; }));
    CHECK(b.session().isLooping());
    b.playSilence(1);
    CHECK(b.session().playhead() >= 0);
    CHECK_FALSE(b.midiOut().isEmpty());
    CHECK(b.allocations() == 0);
}

TEST_CASE("state restores before prepareToPlay") {
    PluginHarness a;
    const auto saved = arrangedState(a);

    Processor p;
    restore(p, saved);
    REQUIRE(waitFor([&] { return p.session().state() == State::Ready; }));
    requireSamePattern(p.session().snapshot()->pattern, a.session().snapshot()->pattern);
}

TEST_CASE("an empty session restores to Empty and stops playback") {
    PluginHarness empty;
    const auto saved = stateOf(empty.processor());

    PluginHarness h;
    h.record(test::clearTake(h.sampleRate()));
    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
    h.playSilence(0.5);
    restore(h.processor(), saved);
    REQUIRE(waitFor([&] { return h.session().state() == State::Empty; }));
    CHECK(h.session().snapshot() == nullptr);
    CHECK_FALSE(h.session().isLooping());
    h.playSilence(0.1);
    const int events = h.midiOut().getNumEvents();
    h.playSilence(1);
    CHECK(h.midiOut().getNumEvents() == events);
    CHECK(h.session().playhead() < 0);
    CHECK(h.allocations() == 0);

    // And a take recorded afterwards starts fresh.
    h.record(test::clearTake(h.sampleRate()));
    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
    CHECK(h.session().snapshot()->settings.overrides.empty());
}

TEST_CASE("repeated restores: the last one wins") {
    PluginHarness a;
    const auto arranged = arrangedState(a);
    PluginHarness empty;
    const auto blank = stateOf(empty.processor());

    PluginHarness h;
    for (int i = 0; i < 5; ++i) {
        restore(h.processor(), arranged);
        restore(h.processor(), blank);
    }
    restore(h.processor(), arranged);
    REQUIRE(waitFor([&] { return settled(h.session()) && h.session().snapshot() != nullptr; }));
    requireSamePattern(h.session().snapshot()->pattern, a.session().snapshot()->pattern);

    restore(h.processor(), arranged);
    restore(h.processor(), blank);
    REQUIRE(waitFor([&] { return h.session().state() == State::Empty; }));
    CHECK(h.session().snapshot() == nullptr);
}

TEST_CASE("state saves and restores on another thread while audio runs") {
    PluginHarness a;
    const auto arranged = arrangedState(a);
    PluginHarness empty;
    const auto blank = stateOf(empty.processor());

    PluginHarness h;
    std::atomic<bool> done{false};
    std::atomic<int> foreign{0}; // saves that were neither state; Catch assertions stay on this thread
    std::thread host([&] {
        for (int i = 0; !done.load(); ++i) {
            restore(h.processor(), i % 3 == 2 ? blank : arranged);
            if (const auto saved = stateOf(h.processor()); saved != arranged && saved != blank)
                ++foreign;
            std::this_thread::sleep_for(std::chrono::milliseconds(i % 7));
        }
    });
    for (int i = 0; i < 40; ++i)
        h.playSilence(0.05);
    done = true;
    host.join();
    CHECK(foreign == 0);
    CHECK(h.allocations() == 0);

    restore(h.processor(), arranged);
    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
    requireSamePattern(h.session().snapshot()->pattern, a.session().snapshot()->pattern);
    CHECK(stateOf(h.processor()) == arranged);
}

TEST_CASE("truncated, corrupt and unknown state restores to Empty") {
    PluginHarness a;
    const auto saved = arrangedState(a);
    const auto* bytes = static_cast<const std::uint8_t*>(saved.getData());
    const auto size = saved.getSize();

    PluginHarness h;
    const auto expectEmpty = [&](const void* data, size_t n) {
        restore(h.processor(), saved);
        REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
        h.processor().setStateInformation(data, static_cast<int>(n));
        REQUIRE(waitFor([&] { return h.session().state() == State::Empty; }));
        CHECK(h.session().snapshot() == nullptr);
    };

    SECTION("truncated") {
        for (const size_t n : {size_t{0}, size_t{3}, size_t{8}, size_t{40}, size / 4, size / 2, size - 1})
            expectEmpty(bytes, n);
        expectEmpty(nullptr, 0);
    }

    SECTION("unknown version, parameters untouched") {
        restore(h.processor(), saved);
        REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
        h.setParameter(param::dial, 0.9f);
        juce::MemoryBlock future(saved);
        static_cast<std::uint8_t*>(future.getData())[4] = 2;
        restore(h.processor(), future);
        REQUIRE(waitFor([&] { return h.session().state() == State::Empty; }));
        CHECK(h.processor().parameters().getRawParameterValue(param::dial.getParamID())->load() == Catch::Approx(0.9f));
    }

    SECTION("garbage") {
        std::mt19937 random(7);
        std::vector<std::uint8_t> noise(size);
        for (auto& b : noise)
            b = static_cast<std::uint8_t>(random());
        expectEmpty(noise.data(), noise.size());
    }

    SECTION("damaged take") {
        // Damaged audio may still decode; whatever it gives, the session settles without crashing.
        std::mt19937 random(11);
        for (int trial = 0; trial < 8; ++trial) {
            juce::MemoryBlock damaged(saved);
            auto* d = static_cast<std::uint8_t*>(damaged.getData());
            for (int i = 0; i < 64; ++i)
                d[size / 2 + random() % (size / 2)] ^= static_cast<std::uint8_t>(1 + random() % 255);
            restore(h.processor(), damaged);
            REQUIRE(waitFor([&] { return settled(h.session()); }));
            h.playSilence(0.05);
        }
        CHECK(h.allocations() == 0);
    }
}

TEST_CASE("saved session format survives a round trip and rejects bad fields") {
    SavedSession saved;
    saved.looping = true;
    saved.tempoShift = -1;
    saved.overrides = {std::nullopt, Drum::OpenHat};
    saved.drums = {Drum::Kick, Drum::OpenHat, Drum::TomLow};
    Take take{std::vector<float>(1000), 22050.5};
    for (size_t i = 0; i < take.samples.size(); ++i)
        take.samples[i] = 1.5f * std::sin(0.01f * static_cast<float>(i)); // beyond full scale
    saved.take = encodeTake(take, HostTiming{97, 12.5});
    REQUIRE(saved.take != nullptr);

    juce::MemoryOutputStream out;
    writeSaved(saved, out);
    juce::MemoryInputStream in(out.getData(), out.getDataSize(), false);
    const auto read = readSaved(in);
    REQUIRE(read);
    CHECK(read->looping);
    CHECK(read->tempoShift == -1);
    CHECK(read->overrides == saved.overrides);
    CHECK(read->drums == saved.drums);
    REQUIRE(read->take->host);
    CHECK(read->take->host->bpm == Catch::Approx(97));
    CHECK(read->take->host->beatAtStart == Catch::Approx(12.5));
    const auto decoded = decodeTake(*read->take);
    REQUIRE(decoded);
    CHECK(decoded->sampleRate == Catch::Approx(22050.5));
    REQUIRE(decoded->samples.size() == take.samples.size());
    for (size_t i = 0; i < take.samples.size(); ++i)
        REQUIRE(decoded->samples[i] == Catch::Approx(take.samples[i]).margin(1e-5));

    // An override that names no drum.
    juce::MemoryBlock bad(out.getData(), out.getDataSize());
    static_cast<std::uint8_t*>(bad.getData())[9] = kDrumCount;
    juce::MemoryInputStream badIn(bad, false);
    CHECK_FALSE(readSaved(badIn));

    // A pin that names no drum.
    juce::MemoryBlock badPin(out.getData(), out.getDataSize());
    static_cast<std::uint8_t*>(badPin.getData())[badPin.getSize() - 1] = kDrumCount;
    juce::MemoryInputStream badPinIn(badPin, false);
    CHECK_FALSE(readSaved(badPinIn));
}
