#include "plugin/support/allocations.h"
#include "processor/sequencer.h"

#include <beatbox/midi.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <vector>

using namespace beatbox;

namespace {

constexpr double kRate = 48000;
constexpr double kBeat = 24000; // samples per beat at 120 bpm

struct Event {
    std::int64_t at;
    bool on;
    int key;
    int velocity;
    bool operator==(const Event&) const = default;
};

class Collector final : public DrumSink {
public:
    Collector() { hits.reserve(1 << 16); }
    void hit(Drum drum, std::uint8_t velocity, int sampleOffset) noexcept override {
        hits.push_back({clock + sampleOffset, true, gmNote(drum), velocity});
    }
    std::vector<Event> hits;
    std::int64_t clock = 0;
};

// Drives a Sequencer in blocks of awkward sizes and records its output with absolute sample times.
class Rig {
public:
    Rig() {
        sequencer.prepare(kRate);
        midi.ensureSize(4096);
        events.reserve(1 << 16);
    }

    // One block; with `host`, the transport runs from `ppq` at the block's first sample.
    void block(const Pattern* pattern, int samples, const Transport& transport = {}, double anchor = 0) {
        midi.clear();
        sink.clock = clock;
        {
            const test::AllocationCounter counter;
            sequencer.process(pattern, anchor, transport, samples, midi, &sink);
            allocations += counter.count();
        }
        for (const auto meta : midi) {
            const auto m = meta.getMessage();
            REQUIRE(m.getChannel() == Sequencer::kChannel);
            REQUIRE(meta.samplePosition >= 0);
            REQUIRE(meta.samplePosition < samples);
            events.push_back({clock + meta.samplePosition, m.isNoteOn(), m.getNoteNumber(), m.getVelocity()});
        }
        clock += samples;
    }

    // Free-running, or host-synced at `bpm` from `ppq` when bpm > 0, for `samples` in awkward blocks.
    void run(const Pattern* pattern, std::int64_t samples, double bpm = 0, double ppq = 0, double anchor = 0) {
        static constexpr std::array sizes{1, 7, 511, 64, 4096, 13, 1000, 333, 2048, 2};
        const std::int64_t begin = clock;
        while (clock - begin < samples) {
            const int n =
                static_cast<int>(std::min<std::int64_t>(sizes[next++ % sizes.size()], samples - (clock - begin)));
            Transport t;
            if (bpm > 0)
                t = {true, bpm, ppq + static_cast<double>(clock - begin) * bpm / 60 / kRate};
            block(pattern, n, t, anchor);
        }
    }

    std::vector<Event> ons() const { return filter(true); }
    std::vector<Event> offs() const { return filter(false); }

    Sequencer sequencer;
    juce::MidiBuffer midi;
    Collector sink;
    std::vector<Event> events;
    std::int64_t clock = 0;
    int allocations = 0;

private:
    std::vector<Event> filter(bool on) const {
        std::vector<Event> out;
        std::copy_if(events.begin(), events.end(), std::back_inserter(out), [&](const Event& e) { return e.on == on; });
        return out;
    }

    size_t next = 0;
};

Note note(double beat, Drum drum, double length = 0.25, std::uint8_t velocity = 100) {
    return {beat, length, drum, velocity, 0, 0};
}

Pattern pattern(std::vector<Note> notes, int bars = 1, double bpm = 120) {
    std::sort(notes.begin(), notes.end(), [](const Note& a, const Note& b) { return a.beat < b.beat; });
    return {bpm, bars, std::move(notes), {}};
}

Event on(double beat, Drum drum, std::uint8_t velocity = 100) {
    return {static_cast<std::int64_t>(beat * kBeat), true, gmNote(drum), velocity};
}

Event off(double beat, Drum drum) { return {static_cast<std::int64_t>(beat * kBeat), false, gmNote(drum), 64}; }

// Every key alternates on and off, in time order, and ends off: no stuck or doubled notes.
void checkBalanced(const std::vector<Event>& events) {
    std::map<int, bool> sounding;
    std::int64_t last = 0;
    for (const auto& e : events) {
        CHECK(e.at >= last);
        last = e.at;
        CHECK(sounding[e.key] != e.on);
        sounding[e.key] = e.on;
    }
    for (const auto& [key, on] : sounding)
        CHECK_FALSE(on);
}

}

template <> struct Catch::StringMaker<Event> {
    static std::string convert(const Event& e) {
        return (e.on ? "on " : "off ") + std::to_string(e.key) + " @" + std::to_string(e.at) + " v"
               + std::to_string(e.velocity);
    }
};

TEST_CASE("every note plays once per loop on its exact sample, whatever the block sizes") {
    const auto p = pattern({note(0, Drum::Kick), note(0, Drum::ClosedHat, 0.1, 60), note(1, Drum::Snare, 0.5, 127),
                            note(1.25, Drum::Kick), note(2.5, Drum::OpenHat, 1), note(3.75, Drum::Rim, 0.125)});
    Rig rig;
    rig.run(&p, static_cast<std::int64_t>(14.8 * kBeat));
    rig.block(nullptr, 64);

    std::vector<Event> expected;
    for (int loop = 0; loop < 4; ++loop)
        for (const auto& n : p.notes)
            if (loop * 4 + n.beat < 14.8)
                expected.push_back(on(loop * 4 + n.beat, n.drum, n.velocity));
    std::stable_sort(expected.begin(), expected.end(), [](const Event& a, const Event& b) { return a.at < b.at; });
    CHECK(rig.ons() == expected);
    CHECK(rig.sink.hits == expected);

    // Each note ends after its length, except the open hat cut off by the stop.
    const auto offs = rig.offs();
    CHECK(std::count(offs.begin(), offs.end(), off(1.5, Drum::Snare)) == 1);
    CHECK(std::count(offs.begin(), offs.end(), off(3.875, Drum::Rim)) == 1);
    CHECK(std::count(offs.begin(), offs.end(), off(12.1, Drum::ClosedHat)) == 1);
    CHECK(std::count(offs.begin(), offs.end(), Event{rig.clock - 64, false, gmNote(Drum::OpenHat), 64}) == 1);
    checkBalanced(rig.events);
    CHECK(rig.allocations == 0);
}

TEST_CASE("notes crossing the loop end are released in the next loop") {
    const auto p = pattern({note(0, Drum::Kick), note(3.5, Drum::Kick, 1), note(3.75, Drum::Snare, 0.5)});
    Rig rig;
    rig.run(&p, static_cast<std::int64_t>(4.5 * kBeat));

    // The long kick is cut by the next kick, off first; the snare ends a quarter beat into the next loop.
    CHECK(rig.events
          == std::vector<Event>{on(0, Drum::Kick), off(0.25, Drum::Kick), on(3.5, Drum::Kick), on(3.75, Drum::Snare),
                                off(4, Drum::Kick), on(4, Drum::Kick), off(4.25, Drum::Kick), off(4.25, Drum::Snare)});
    CHECK(rig.allocations == 0);
}

TEST_CASE("a new pattern takes over at the same position without cutting or sticking notes") {
    const auto a = pattern({note(0, Drum::Kick, 2), note(0.5, Drum::OpenHat, 3)});
    const auto b = pattern({note(0, Drum::Crash), note(1.5, Drum::Snare), note(3, Drum::Kick)});
    Rig rig;
    rig.run(&a, static_cast<std::int64_t>(kBeat));
    rig.run(&b, static_cast<std::int64_t>(4 * kBeat));
    rig.block(nullptr, 1);

    CHECK(rig.ons()
          == std::vector<Event>{on(0, Drum::Kick), on(0.5, Drum::OpenHat), on(1.5, Drum::Snare), on(3, Drum::Kick),
                                on(4, Drum::Crash)});
    const auto offs = rig.offs();
    CHECK(std::count(offs.begin(), offs.end(), off(2, Drum::Kick)) == 1);      // a's kick, at its own time
    CHECK(std::count(offs.begin(), offs.end(), off(3.5, Drum::OpenHat)) == 1); // a's hat too
    checkBalanced(rig.events);

    SECTION("a longer pattern continues from the same beat") {
        const auto c = pattern({note(5, Drum::TomLow), note(6, Drum::TomHigh)}, 2);
        rig.run(&b, static_cast<std::int64_t>(kBeat)); // to beat 1 of a fresh loop
        const auto before = rig.events.size();
        const auto start = rig.clock;
        rig.run(&c, static_cast<std::int64_t>(5.5 * kBeat));
        CHECK(rig.events.at(before)
              == Event{start + static_cast<std::int64_t>(4 * kBeat), true, gmNote(Drum::TomLow), 100});
        rig.block(nullptr, 1);
        checkBalanced(rig.events);
    }
    CHECK(rig.allocations == 0);
}

TEST_CASE("host-synced playback follows the host's position, anchor and jumps") {
    const auto p = pattern({note(0, Drum::Kick), note(1, Drum::Snare), note(2, Drum::Kick), note(3, Drum::Snare)});
    Rig rig;

    // Host at quarter note 9: pattern beat 1. The next pattern beat is one beat away.
    rig.run(&p, static_cast<std::int64_t>(2 * kBeat), 120, 9);
    CHECK(rig.ons() == std::vector<Event>{on(0, Drum::Snare), on(1, Drum::Kick)});
    CHECK(rig.sequencer.position() == Catch::Approx(3));

    // Anchored at quarter note 2, host at 2 + 4k is pattern beat 0.
    const auto start = rig.clock;
    rig.run(&p, 1, 120, 10, 2);
    CHECK(rig.events.back() == Event{start, true, gmNote(Drum::Kick), 100});

    // Jumping back mid-note: notes follow the new position and the old one still ends.
    rig.block(nullptr, 1);
    rig.events.clear();
    rig.clock = 0;
    rig.run(&p, static_cast<std::int64_t>(0.1 * kBeat), 120, 0);
    rig.run(&p, static_cast<std::int64_t>(1.5 * kBeat), 120, 2.9);
    rig.block(nullptr, 1);
    CHECK(rig.ons() == std::vector<Event>{on(0, Drum::Kick), on(0.2, Drum::Snare), on(1.2, Drum::Kick)});
    checkBalanced(rig.events);
    CHECK(rig.allocations == 0);
}

TEST_CASE("host jitter below a jump neither drops nor doubles notes") {
    const auto p =
        pattern({note(0, Drum::Kick), note(0.5, Drum::ClosedHat), note(1, Drum::Snare), note(1.5, Drum::ClosedHat),
                 note(2, Drum::Kick), note(2.5, Drum::ClosedHat), note(3, Drum::Snare), note(3.5, Drum::ClosedHat)});
    Rig rig;
    const double perSample = 120.0 / 60 / kRate;
    std::int64_t played = 0;
    const auto total = static_cast<std::int64_t>(16 * kBeat);
    for (int i = 0; played < total; ++i) {
        const int n = static_cast<int>(std::min<std::int64_t>(37 + (i * 131) % 900, total - played));
        const double jitter = (i % 3 - 1) * 1e-4; // beats: 2.4 samples, well under a jump
        rig.block(&p, n, {true, 120, static_cast<double>(played) * perSample + jitter});
        played += n;
    }
    rig.block(nullptr, 1);
    CHECK(rig.ons().size() == 32);
    for (const auto& e : rig.ons()) {
        const auto r = e.at % static_cast<std::int64_t>(kBeat / 2);
        CHECK(std::min<std::int64_t>(r, static_cast<std::int64_t>(kBeat / 2) - r) <= 3);
    }
    checkBalanced(rig.events);
}

TEST_CASE("tempo changes keep the musical position") {
    const auto fast = pattern({note(0, Drum::Kick), note(3, Drum::Snare)});
    auto slow = fast;
    slow.bpm = 60;

    SECTION("free-running, from the pattern") {
        Rig rig;
        rig.run(&fast, static_cast<std::int64_t>(2 * kBeat));
        rig.run(&slow, static_cast<std::int64_t>(3 * kBeat));
        CHECK(rig.ons() == std::vector<Event>{on(0, Drum::Kick), on(4, Drum::Snare)});
    }
    SECTION("host-synced, from the host") {
        Rig rig;
        rig.run(&fast, static_cast<std::int64_t>(2 * kBeat), 120, 0);
        rig.run(&fast, static_cast<std::int64_t>(3 * kBeat), 60, 2);
        CHECK(rig.ons() == std::vector<Event>{on(0, Drum::Kick), on(4, Drum::Snare)});
    }
}

TEST_CASE("stopping ends sounding notes at once; the free loop restarts from the top") {
    const auto p = pattern({note(0, Drum::Kick, 2), note(1, Drum::Snare)});
    Rig rig;
    rig.run(&p, static_cast<std::int64_t>(2.5 * kBeat), 120, 6); // host from pattern beat 2
    CHECK(rig.ons() == std::vector<Event>{on(2, Drum::Kick)});

    // The transport stops: free-running from beat 0, the sounding kick released before it plays again.
    const auto stopped = rig.clock;
    rig.run(&p, static_cast<std::int64_t>(kBeat));
    CHECK(rig.ons().at(1) == Event{stopped, true, gmNote(Drum::Kick), 100});
    CHECK(rig.sequencer.position() > 0.99);

    rig.block(nullptr, 100);
    CHECK(rig.events.back() == Event{rig.clock - 100, false, gmNote(Drum::Kick), 64});
    CHECK(rig.sequencer.position() < 0);
    checkBalanced(rig.events);
    CHECK(rig.allocations == 0);
}
