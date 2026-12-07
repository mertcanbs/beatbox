#include "plugin/support/harness.h"

#include "processor/parameters.h"

#include <beatbox/midi.h>

#include <catch2/catch_test_macros.hpp>

#include <map>

using namespace beatbox;
using test::PluginHarness;
using test::waitFor;

namespace {

struct Counts {
    int ons = 0;
    int offs = 0;
    bool balanced = true; // every key alternates on and off and ends off
};

Counts countMidi(const juce::MidiBuffer& midi) {
    Counts c;
    std::map<int, bool> sounding;
    for (const auto meta : midi) {
        const auto m = meta.getMessage();
        CHECK(m.getChannel() == 10);
        if (!m.isNoteOnOrOff())
            continue;
        (m.isNoteOn() ? c.ons : c.offs)++;
        c.balanced = c.balanced && sounding[m.getNoteNumber()] != m.isNoteOn();
        sounding[m.getNoteNumber()] = m.isNoteOn();
    }
    for (const auto& [key, on] : sounding)
        c.balanced = c.balanced && !on;
    return c;
}

}

TEST_CASE("a new take loops as MIDI at once, and stops cleanly") {
    PluginHarness h;
    CHECK_FALSE(h.session().isLooping());
    CHECK(h.session().playhead() < 0);
    h.record(test::clearTake(h.sampleRate()));
    REQUIRE(waitFor([&] { return h.session().state() == Session::State::Ready; }));
    CHECK(h.session().isLooping());

    const auto snap = h.session().snapshot();
    const double seconds = snap->pattern.bars * 4 * 60 / snap->pattern.bpm;
    h.playSilence(seconds * 2);
    const double length = snap->pattern.bars * 4;
    CHECK(h.session().playhead() >= 0);
    CHECK(h.session().playhead() < length);

    // Moving the dial and reassigning a lane swap the pattern under the playhead.
    h.setParameter(param::dial, 0.1f);
    h.playSilence(0.3);
    h.session().setVoiceDrum(0, Drum::Crash);
    h.playSilence(seconds);

    h.session().setLooping(false);
    CHECK_FALSE(h.session().isLooping());
    h.playSilence(0.05);
    CHECK(h.session().playhead() < 0);
    const auto counts = countMidi(h.midiOut());
    CHECK(counts.ons >= 2 * static_cast<int>(snap->pattern.notes.size()));
    CHECK(counts.balanced);

    h.playSilence(seconds);
    CHECK(countMidi(h.midiOut()).ons == counts.ons);
    CHECK(h.allocations() == 0);
}
