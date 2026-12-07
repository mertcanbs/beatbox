#include "plugin/support/harness.h"

#include "processor/parameters.h"

#include <beatbox/midi.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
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

namespace {

float peakOf(const std::vector<float>& audio, size_t from = 0, size_t to = SIZE_MAX) {
    float p = 0;
    for (size_t i = from; i < std::min(to, audio.size()); ++i)
        p = std::max(p, std::abs(audio[i]));
    return p;
}

void recordReady(PluginHarness& h) {
    h.record(test::clearTake(h.sampleRate()));
    REQUIRE(waitFor([&] { return h.session().state() == Session::State::Ready; }));
}

}

TEST_CASE("the looping pattern is heard through the preview kit, and not when preview is off") {
    PluginHarness h;
    recordReady(h);
    const auto snap = h.session().snapshot();
    const double seconds = snap->pattern.bars * 4 * 60 / snap->pattern.bpm;
    const float heard = peakOf(h.playSilence(seconds));
    CHECK(heard > 0.05f);
    CHECK(heard < 1.0f);

    h.setParameter(param::preview, 0);
    h.playSilence(0.2);
    CHECK(peakOf(h.playSilence(seconds)) <= 0.0f);
    CHECK_FALSE(countMidi(h.midiOut()).ons == 0); // MIDI goes on regardless
    CHECK(h.allocations() == 0);
}

TEST_CASE("preview level maps to gain as its square") {
    PluginHarness full;
    PluginHarness half;
    full.setParameter(param::previewLevel, 1);
    half.setParameter(param::previewLevel, 0.5f);
    recordReady(full);
    recordReady(half);
    full.playSilence(0.05); // past the level ramp
    half.playSilence(0.05);
    const auto a = full.playSilence(2);
    const auto b = half.playSilence(2);
    REQUIRE(peakOf(a) > 0.05f);
    CHECK(peakOf(b) / peakOf(a) == Catch::Approx(0.25).epsilon(0.02));
}

TEST_CASE("switching preview off mid-note fades without a click, and nothing rings when it is back on") {
    PluginHarness on;
    PluginHarness off;
    recordReady(on);
    recordReady(off);
    const auto block = static_cast<size_t>(PluginHarness::kBlock);

    // Both play the same notes; `off` is switched off right after the first block with a loud hit.
    std::vector<float> a;
    std::vector<float> b;
    size_t at = 0;
    for (;; at += block) {
        REQUIRE(at < static_cast<size_t>(on.sampleRate() * 4));
        const auto x = on.playSilence(static_cast<double>(block) / on.sampleRate());
        const auto y = off.playSilence(static_cast<double>(block) / off.sampleRate());
        a.insert(a.end(), x.begin(), x.end());
        b.insert(b.end(), y.begin(), y.end());
        if (peakOf(x) > 0.1f)
            break;
    }
    CHECK(a == b);
    // The reference stops taking notes too, by stopping the loop, but lets the kit ring on.
    on.session().setLooping(false);
    off.setParameter(param::preview, 0);
    const auto x = on.playSilence(0.2);
    const auto y = off.playSilence(0.2);

    // Gain after the switch: continuous at the cut, then falling.
    float previous = 1.0f;
    for (size_t i = 0; i < y.size(); ++i) {
        if (std::abs(x[i]) < 0.02f)
            continue;
        const float gain = y[i] / x[i];
        CHECK(gain <= previous + 1e-3f);
        if (i < 16)
            CHECK(gain > 0.95f);
        previous = gain;
    }
    CHECK(peakOf(x) > 0.01f);
    CHECK(peakOf(y, static_cast<size_t>(0.13 * off.sampleRate())) <= 0.0f);

    // The cut hit must not resume when preview comes back with nothing new playing.
    off.session().setLooping(false);
    off.playSilence(0.05);
    off.setParameter(param::preview, 1);
    CHECK(peakOf(off.playSilence(0.5)) <= 0.0f);
    CHECK(on.allocations() == 0);
    CHECK(off.allocations() == 0);
}
