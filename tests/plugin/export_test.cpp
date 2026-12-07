#include "plugin/support/allocations.h"
#include "plugin/support/harness.h"

#include "processor/midi_mirror.h"

#include <beatbox/midi.h>

#include <catch2/catch_test_macros.hpp>

#include <mutex>

#if JUCE_MAC
#include <CoreMIDI/CoreMIDI.h>
#endif

using namespace beatbox;
using test::PluginHarness;
using test::waitFor;

TEST_CASE("exportMidiFile writes the current pattern as a named MIDI file") {
    PluginHarness h;
    CHECK(h.session().exportMidiFile() == juce::File());

    h.record(test::clearTake(h.sampleRate()));
    REQUIRE(waitFor([&] { return h.session().state() == Session::State::Ready; }));
    const auto snap = h.session().snapshot();
    const auto file = h.session().exportMidiFile();
    REQUIRE(file.existsAsFile());
    CHECK(file.getFileName() == "Beatbox " + juce::String(juce::roundToInt(snap->pattern.bpm)) + "bpm.mid");

    juce::MemoryBlock bytes;
    REQUIRE(file.loadFileAsData(bytes));
    const auto expected = toMidiFile(snap->pattern);
    CHECK(bytes == juce::MemoryBlock(expected.data(), expected.size()));

    juce::FileInputStream in(file);
    juce::MidiFile midi;
    REQUIRE(midi.readFrom(in));
    const int ppq = midi.getTimeFormat();
    REQUIRE(ppq > 0);
    std::vector<const juce::MidiMessage*> ons;
    for (int t = 0; t < midi.getNumTracks(); ++t)
        for (const auto* e : *midi.getTrack(t))
            if (e->message.isNoteOn())
                ons.push_back(&e->message);
    REQUIRE(ons.size() == snap->pattern.notes.size());
    for (size_t i = 0; i < ons.size(); ++i) {
        const Note& n = snap->pattern.notes[i];
        CHECK(ons[i]->getChannel() == 10);
        CHECK(ons[i]->getNoteNumber() == gmNote(n.drum));
        CHECK(ons[i]->getVelocity() == n.velocity);
        CHECK(juce::roundToInt(ons[i]->getTimeStamp()) == juce::roundToInt(n.beat * ppq));
    }

    // Each export has its own file; the earlier one stays for a drag still in progress.
    const auto again = h.session().exportMidiFile();
    CHECK(again != file);
    CHECK(again.getFileName() == file.getFileName());
    CHECK(file.existsAsFile());
}

TEST_CASE("exportMidiFile deletes exports older than an hour") {
    PluginHarness h;
    h.record(test::clearTake(h.sampleRate()));
    REQUIRE(waitFor([&] { return h.session().state() == Session::State::Ready; }));
    const auto root = h.session().exportMidiFile().getParentDirectory().getParentDirectory();
    const auto stale = root.getChildFile("stale-test-export");
    REQUIRE(stale.createDirectory());
    const auto old = stale.getChildFile("Beatbox 90bpm.mid");
    REQUIRE(old.replaceWithText("x"));
    REQUIRE(old.setLastModificationTime(juce::Time::getCurrentTime() - juce::RelativeTime::hours(2)));
    const auto recent = h.session().exportMidiFile();
    const auto fresh = h.session().exportMidiFile();
    CHECK_FALSE(stale.exists());
    CHECK(recent.existsAsFile());
    CHECK(fresh.existsAsFile());
}

TEST_CASE("MidiMirror sends queued events from its own thread, in order and on time") {
    std::mutex mutex;
    std::vector<std::pair<juce::MidiMessage, double>> sent;
    {
        MidiMirror mirror([&](const juce::MidiMessage& m) {
            const std::lock_guard lock(mutex);
            sent.emplace_back(m, juce::Time::getMillisecondCounterHiRes());
        });
        juce::MidiBuffer midi;
        midi.ensureSize(256);
        midi.addEvent(juce::MidiMessage::noteOn(10, 36, std::uint8_t{100}), 0);
        midi.addEvent(juce::MidiMessage::noteOff(10, 36, std::uint8_t{64}), 10);
        midi.addEvent(juce::MidiMessage::noteOn(10, 38, std::uint8_t{90}), 4800); // 100 ms at 48 kHz
        const double start = juce::Time::getMillisecondCounterHiRes();
        {
            const test::AllocationCounter counter;
            mirror.push(midi, 48000);
            CHECK(counter.count() == 0);
        }
        REQUIRE(waitFor([&] {
            const std::lock_guard lock(mutex);
            return sent.size() == 3;
        }));
        const std::lock_guard lock(mutex);
        CHECK(sent[0].first.isNoteOn());
        CHECK(sent[0].first.getNoteNumber() == 36);
        CHECK(sent[1].first.isNoteOff());
        CHECK(sent[2].first.getNoteNumber() == 38);
        CHECK(sent[2].first.getVelocity() == 90);
        CHECK(sent[2].second - start >= 95);
    }
    // Closing ends whatever may still sound.
    CHECK(sent.size() == 4);
    CHECK(sent.back().first.isAllNotesOff());
}

#if JUCE_MAC
// Creates a real system MIDI port, so it runs only on request: beatbox_plugin_tests "[.system]".
TEST_CASE("the virtual port is listed among the system's MIDI sources", "[.system]") {
    const auto mirror = MidiMirror::openVirtualPort("Beatbox Test");
    REQUIRE(mirror != nullptr);
    CHECK(waitFor(
        [] {
            for (ItemCount i = 0; i < MIDIGetNumberOfSources(); ++i) {
                CFStringRef name = nullptr;
                if (MIDIObjectGetStringProperty(MIDIGetSource(i), kMIDIPropertyName, &name) != noErr || !name)
                    continue;
                const auto found = juce::String::fromCFString(name) == "Beatbox Test";
                CFRelease(name);
                if (found)
                    return true;
            }
            return false;
        },
        5));
}
#endif
