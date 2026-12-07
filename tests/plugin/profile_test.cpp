#include "plugin/support/editor_probe.h"
#include "plugin/support/harness.h"

#include "processor/parameters.h"
#include "processor/profile_store.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <cmath>
#include <thread>

using namespace beatbox;
using test::EditorProbe;
using test::PluginHarness;
using test::waitFor;
using State = Session::State;

namespace {

// Profile::match of one lesson on the very sound: 1 - exp(-weight / 0.5).
const float kTaught = 1 - std::exp(-2.0f);
const float kApproved = 1 - std::exp(-0.5f);

// A fresh folder under the temporary directory, unique across test processes, deleted afterwards; profile.json inside it does not exist yet.
struct TempProfile {
    TempProfile()
        : folder(juce::File::getSpecialLocation(juce::File::tempDirectory)
                     .getChildFile("beatbox-profile-test-" + juce::Uuid().toString())) {}
    ~TempProfile() { folder.deleteRecursively(); }
    juce::File file() const { return folder.getChildFile("Beatbox").getChildFile("profile.json"); }
    const juce::File folder;
};

Descriptor sound(float x) {
    Descriptor d;
    d.brightness = x;
    d.noisiness = 1 - x;
    d.bands[static_cast<size_t>(x * (kBandCount - 1))] = 1;
    return d;
}

float match(const Profile& p, const Descriptor& d, Drum drum) { return p.match(d)[static_cast<size_t>(drum)]; }

std::shared_ptr<const Snapshot> recordClearTake(PluginHarness& h) {
    const auto before = h.session().snapshot();
    h.record(test::clearTake(h.sampleRate()));
    REQUIRE(waitFor([&] {
        const auto s = h.session().snapshot();
        return h.session().state() == State::Ready && s != nullptr && s != before;
    }));
    return h.session().snapshot();
}

const Descriptor& centroid(const Snapshot& snap, int voice) {
    return snap.analysis->voices.at(static_cast<size_t>(voice)).centroid;
}

// A drum the engine did not choose for voice 0.
Drum unlikely(const Snapshot& snap) {
    return snap.pattern.voiceDrums.at(0) == Drum::Crash ? Drum::TomLow : Drum::Crash;
}

juce::MemoryBlock stateOf(Processor& p) {
    juce::MemoryBlock block;
    p.getStateInformation(block);
    return block;
}

}

TEST_CASE("profile store: a round trip through the file") {
    TempProfile temp;
    ProfileStore store(temp.file());
    CHECK(store.load()->empty());
    CHECK_FALSE(temp.folder.exists()); // reading creates nothing

    REQUIRE(store.change([](Profile& p) { p.learn(sound(0.2f), Drum::TomMid); }));
    REQUIRE(temp.file().existsAsFile());
    CHECK(Profile::fromJson(temp.file().loadFileAsString().toStdString()).toJson() == store.load()->toJson());

    ProfileStore other(temp.file());
    CHECK(match(*other.load(), sound(0.2f), Drum::TomMid) > 0.8f);
    CHECK(temp.folder.getChildFile("Beatbox").findChildFiles(juce::File::findFiles, false, "*").size() == 1);

    REQUIRE(other.forget());
    CHECK_FALSE(temp.file().exists());
    CHECK(store.load()->empty());
}

TEST_CASE("profile store: stores writing in turn lose nothing") {
    TempProfile temp;
    ProfileStore a(temp.file());
    ProfileStore b(temp.file());
    CHECK(a.load()->empty());
    CHECK(b.load()->empty());
    REQUIRE(a.change([](Profile& p) { p.learn(sound(0.1f), Drum::Kick); }));
    REQUIRE(b.change([](Profile& p) { p.learn(sound(0.5f), Drum::Snare); })); // b never loaded a's change
    REQUIRE(a.change([](Profile& p) { p.learn(sound(0.9f), Drum::ClosedHat); }));
    for (auto* store : {&a, &b}) {
        const auto p = store->load();
        CHECK(match(*p, sound(0.1f), Drum::Kick) > 0.8f);
        CHECK(match(*p, sound(0.5f), Drum::Snare) > 0.8f);
        CHECK(match(*p, sound(0.9f), Drum::ClosedHat) > 0.8f);
    }

    // At the same time, from several threads: every lesson lands.
    constexpr int kThreads = 4, kEach = 10;
    std::vector<std::thread> threads;
    std::atomic<int> failed{0};
    for (int t = 0; t < kThreads; ++t)
        threads.emplace_back([&, t] {
            ProfileStore store(temp.file());
            for (int i = 0; i < kEach; ++i)
                if (!store.change(
                        [&](Profile& p) { p.learn(sound(0.1f), Drum::Kick, 0.01f * static_cast<float>(t + 1)); }))
                    ++failed;
        });
    for (auto& t : threads)
        t.join();
    CHECK(failed == 0);
    // Kick evidence: 1 + 10 * (0.01 + 0.02 + 0.03 + 0.04) = 2, and exp(-2 / 0.5) leaves 0.018.
    CHECK(match(*ProfileStore(temp.file()).load(), sound(0.1f), Drum::Kick) > 0.98f);
}

TEST_CASE("profile store: corrupt, missing and disabled") {
    TempProfile temp;
    ProfileStore store(temp.file());
    REQUIRE(temp.file().getParentDirectory().createDirectory());
    const juce::String garbage = "{\"version\":1,\"entries\":[{\"drum\":";
    REQUIRE(temp.file().replaceWithText(garbage));
    CHECK(store.load()->empty());
    CHECK(temp.file().loadFileAsString() == garbage); // kept until there is something to learn

    REQUIRE(store.change([](Profile& p) { p.learn(sound(0.3f), Drum::Rim); }));
    CHECK(match(*ProfileStore(temp.file()).load(), sound(0.3f), Drum::Rim) > 0.8f);

    // Changed on disk by someone else: noticed by size or time.
    REQUIRE(temp.file().replaceWithText("not json"));
    CHECK(store.load()->empty());

    ProfileStore none{juce::File()};
    CHECK(none.load()->empty());
    CHECK_FALSE(none.change([](Profile& p) { p.learn(sound(0.3f), Drum::Rim); }));
    CHECK_FALSE(none.forget());
}

TEST_CASE("tests run without a profile by default") { CHECK(ProfileStore::defaultFile() == juce::File()); }

TEST_CASE("a reassignment teaches the next take, not the current one") {
    TempProfile temp;
    PluginHarness h(48000, {}, temp.file());
    const auto first = recordClearTake(h);
    const Drum chosen = unlikely(*first);
    const auto others = first->pattern.voiceDrums;

    h.session().setVoiceDrum(0, chosen);
    REQUIRE(waitFor([&] { return h.session().snapshot()->pattern.voiceDrums.at(0) == chosen; }));
    ProfileStore store(temp.file());
    REQUIRE(waitFor([&] { return match(*store.load(), centroid(*first, 0), chosen) > 0.8f; }));
    // The rest of this take keeps its lanes, however the dial moves.
    h.setParameter(param::dial, 0.2f);
    h.setParameter(param::dial, 0.5f);
    REQUIRE(waitFor([&] { return h.session().snapshot()->settings.dial == Catch::Approx(0.5f); }));
    for (size_t v = 1; v < others.size(); ++v)
        CHECK(h.session().snapshot()->pattern.voiceDrums[v] == others[v]);

    // The same sounds again: the new take starts with the taught drum, and it is no correction.
    const auto second = recordClearTake(h);
    CHECK(second->pattern.voiceDrums.at(0) == chosen);
    CHECK(second->corrections.empty());
    CHECK(second->settings.overrides.empty());
    CHECK(h.allocations() == 0);
}

TEST_CASE("last word wins, once per voice") {
    TempProfile temp;
    PluginHarness h(48000, {}, temp.file());
    const auto snap = recordClearTake(h);
    REQUIRE(snap->analysis->voices.size() >= 2);
    ProfileStore store(temp.file());
    const auto& voice0 = centroid(*snap, 0);
    const auto& voice1 = centroid(*snap, 1);
    const Drum approvedDrum = snap->pattern.voiceDrums[1];

    SECTION("reassigned twice: only the second choice") {
        h.session().setVoiceDrum(0, Drum::TomHigh);
        REQUIRE(waitFor([&] { return match(*store.load(), voice0, Drum::TomHigh) > 0.8f; }));
        h.session().setVoiceDrum(0, Drum::TomLow);
        REQUIRE(waitFor([&] { return match(*store.load(), voice0, Drum::TomLow) > 0.8f; }));
        CHECK(match(*store.load(), voice0, Drum::TomHigh) == 0.0f);
        h.session().setVoiceDrum(0, Drum::TomHigh);
        REQUIRE(waitFor([&] { return match(*store.load(), voice0, Drum::TomHigh) > 0.8f; }));
        CHECK(match(*store.load(), voice0, Drum::TomLow) == 0.0f);
        CHECK(match(*store.load(), voice0, Drum::TomHigh) == Catch::Approx(kTaught)); // one lesson
    }

    SECTION("exported repeatedly: approved once; reassigned later: a correction") {
        for (int i = 0; i < 5; ++i) {
            REQUIRE(h.session().exportMidiFile() != juce::File());
            REQUIRE(waitFor([&] { return match(*store.load(), voice1, approvedDrum) > 0.0f; }));
            h.playSilence(0.05); // a few worker polls
            CHECK(match(*store.load(), voice1, approvedDrum) == Catch::Approx(kApproved));
        }
        const Drum other = approvedDrum == Drum::Crash ? Drum::TomLow : Drum::Crash;
        h.session().setVoiceDrum(1, other);
        REQUIRE(waitFor([&] { return match(*store.load(), voice1, other) > 0.8f; }));
        CHECK(match(*store.load(), voice1, approvedDrum) == 0.0f);
        // Exported again: the reassigned lane is no approval.
        REQUIRE(h.session().exportMidiFile() != juce::File());
        h.playSilence(0.05);
        CHECK(match(*store.load(), voice1, other) == Catch::Approx(kTaught));
    }
    CHECK(h.allocations() == 0);
}

TEST_CASE("a lesson is written when the session closes straight after it") {
    TempProfile temp;
    std::shared_ptr<const Snapshot> snap;
    {
        PluginHarness h(48000, {}, temp.file());
        snap = recordClearTake(h);
        h.session().setVoiceDrum(0, unlikely(*snap));
    }
    CHECK(match(*ProfileStore(temp.file()).load(), centroid(*snap, 0), unlikely(*snap)) > 0.8f);
}

TEST_CASE("another instance picks a lesson up at its next take") {
    TempProfile temp;
    PluginHarness a(48000, {}, temp.file());
    PluginHarness b(48000, {}, temp.file());
    const auto snapA = recordClearTake(a);
    const auto snapB = recordClearTake(b);
    const Drum chosen = unlikely(*snapA);
    a.session().setVoiceDrum(0, chosen);
    ProfileStore store(temp.file());
    REQUIRE(waitFor([&] { return match(*store.load(), centroid(*snapA, 0), chosen) > 0.8f; }));

    b.setParameter(param::dial, 0.4f);
    REQUIRE(waitFor([&] { return b.session().snapshot()->settings.dial == Catch::Approx(0.4f); }));
    CHECK(b.session().snapshot()->pattern.voiceDrums == snapB->pattern.voiceDrums);
    CHECK(recordClearTake(b)->pattern.voiceDrums.at(0) == chosen);
}

TEST_CASE("forget my sounds clears the profile") {
    TempProfile temp;
    PluginHarness h(48000, {}, temp.file());
    const auto snap = recordClearTake(h);
    h.session().setVoiceDrum(0, unlikely(*snap));
    REQUIRE(waitFor([&] { return temp.file().existsAsFile(); }));

    auto editor = std::make_unique<Editor>(h.processor());
    EditorProbe probe(*editor);
    probe.openSettings();
    auto* panel = dynamic_cast<SettingsPanel*>(probe.popover().contentComponent());
    REQUIRE(panel != nullptr);
    const auto button = [&](const juce::String& title) -> juce::Button* {
        for (auto* c : panel->getChildren())
            if (auto* b = dynamic_cast<juce::Button*>(c); b != nullptr && b->getTitle() == title && b->isVisible())
                return b;
        return nullptr;
    };
    REQUIRE(button("Forget my sounds") != nullptr);
    CHECK(button("Forget") == nullptr);
    button("Forget my sounds")->onClick();
    CHECK(panel->confirming());
    button("Cancel")->onClick();
    CHECK_FALSE(panel->confirming());
    h.playSilence(0.05);
    CHECK(temp.file().existsAsFile());

    button("Forget my sounds")->onClick();
    button("Forget")->onClick();
    CHECK_FALSE(probe.popover().isOpen());
    REQUIRE(waitFor([&] { return !temp.file().exists(); }));

    // The next take starts from nothing.
    CHECK(recordClearTake(h)->pattern.voiceDrums == snap->pattern.voiceDrums);
}

TEST_CASE("a saved project keeps its drums under a profile that has learnt since") {
    TempProfile before, after;
    PluginHarness a(48000, {}, before.file());
    const auto saved = recordClearTake(a);
    const auto state = stateOf(a.processor());

    // Another profile has learnt other drums for these very sounds.
    REQUIRE(ProfileStore(after.file()).change([&](Profile& p) {
        for (size_t v = 0; v < saved->analysis->voices.size(); ++v)
            p.learn(saved->analysis->voices[v].centroid,
                    saved->pattern.voiceDrums[v] == Drum::Crash ? Drum::TomLow : Drum::Crash);
    }));
    PluginHarness fresh(48000, {}, after.file());
    REQUIRE(recordClearTake(fresh)->pattern.voiceDrums != saved->pattern.voiceDrums);

    PluginHarness b(48000, {}, after.file());
    b.processor().setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    REQUIRE(waitFor([&] { return b.session().state() == State::Ready; }));
    const auto restored = b.session().snapshot();
    CHECK(restored->pattern.voiceDrums == saved->pattern.voiceDrums);
    CHECK(restored->corrections.empty()); // pins are no corrections
    CHECK(stateOf(b.processor()) == state);

    // Pins are not learnt, and a pinned lane exported counts as untouched: a quiet approval.
    const auto profileBefore = ProfileStore(after.file()).load()->toJson();
    b.playSilence(0.1);
    CHECK(ProfileStore(after.file()).load()->toJson() == profileBefore);
    REQUIRE(b.session().exportMidiFile() != juce::File());
    REQUIRE(waitFor([&] { return ProfileStore(after.file()).load()->toJson() != profileBefore; }));
}

TEST_CASE("state saved before pins still loads, interpreted afresh") {
    PluginHarness a;
    recordClearTake(a);
    a.session().setVoiceDrum(0, Drum::Crash);
    REQUIRE(waitFor([&] { return a.session().snapshot()->pattern.voiceDrums.at(0) == Drum::Crash; }));
    auto state = stateOf(a.processor());
    // Version 1 ended after the take: drop the pins.
    const auto voices = a.session().snapshot()->pattern.voiceDrums.size();
    state.setSize(state.getSize() - 4 - voices);

    PluginHarness b;
    b.processor().setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    REQUIRE(waitFor([&] { return b.session().state() == State::Ready; }));
    const auto restored = b.session().snapshot();
    CHECK(restored->pattern.voiceDrums == a.session().snapshot()->pattern.voiceDrums);
    REQUIRE_FALSE(restored->corrections.empty());
    CHECK(restored->corrections[0] == Drum::Crash);
}
