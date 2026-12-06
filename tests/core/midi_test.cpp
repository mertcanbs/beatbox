#include <beatbox/midi.h>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

using namespace beatbox;

namespace {

struct Event {
    std::uint32_t tick = 0;
    std::uint8_t status = 0; // 0xFF for meta
    std::uint8_t type = 0;   // meta type
    std::vector<std::uint8_t> data;
};

struct ParsedNote {
    std::uint32_t on = 0, off = 0;
    int key = 0, velocity = 0;
};

struct Smf {
    int format = -1, tracks = -1, division = -1;
    std::vector<Event> events;

    const Event* meta(std::uint8_t type) const {
        for (const Event& e : events)
            if (e.status == 0xFF && e.type == type)
                return &e;
        return nullptr;
    }
};

// Strict reader: fails the test on anything a picky importer could choke on.
Smf parse(const std::vector<std::uint8_t>& f) {
    Smf smf;
    size_t p = 0;
    const auto byte = [&] {
        REQUIRE(p < f.size());
        return f[p++];
    };
    const auto be = [&](int n) {
        std::uint32_t v = 0;
        for (int i = 0; i < n; ++i)
            v = v << 8 | byte();
        return v;
    };
    const auto vlq = [&] {
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            const std::uint8_t b = byte();
            v = v << 7 | (b & 0x7Fu);
            if (!(b & 0x80))
                return v;
        }
        FAIL("variable-length quantity longer than 4 bytes");
        return v;
    };
    const auto tag = [&](const char* id) {
        for (int i = 0; i < 4; ++i)
            REQUIRE(byte() == std::uint8_t(id[i]));
    };

    tag("MThd");
    REQUIRE(be(4) == 6);
    smf.format = int(be(2));
    smf.tracks = int(be(2));
    smf.division = int(be(2));
    tag("MTrk");
    const std::uint32_t length = be(4);
    REQUIRE(p + length == f.size()); // one chunk, nothing trailing
    std::uint32_t tick = 0;
    std::uint8_t running = 0;
    bool ended = false;
    while (p < f.size()) {
        REQUIRE_FALSE(ended); // end-of-track is last
        tick += vlq();
        Event e{tick, 0, 0, {}};
        std::uint8_t b = byte();
        if (b == 0xFF) {
            e.status = 0xFF;
            e.type = byte();
            const std::uint32_t n = vlq();
            for (std::uint32_t i = 0; i < n; ++i)
                e.data.push_back(byte());
            ended = e.type == 0x2F;
        } else {
            REQUIRE(b != 0xF0);
            REQUIRE(b != 0xF7);
            if (b & 0x80) {
                running = b;
                b = byte();
            }
            REQUIRE(running);
            e.status = running;
            e.data = {b, byte()};
            REQUIRE(e.data[0] < 0x80);
            REQUIRE(e.data[1] < 0x80);
        }
        smf.events.push_back(std::move(e));
    }
    REQUIRE(ended);
    return smf;
}

std::uint32_t endTick(const Smf& smf) {
    const Event* e = smf.meta(0x2F);
    REQUIRE(e);
    REQUIRE(e->data.empty());
    return e->tick;
}

// Pairs every note-on with its note-off; fails on stray offs, overlapping same-pitch notes or wrong channel.
std::vector<ParsedNote> notes(const Smf& smf) {
    std::vector<ParsedNote> out;
    std::array<int, 128> open;
    open.fill(-1);
    for (const Event& e : smf.events) {
        if (e.status == 0xFF)
            continue;
        REQUIRE((e.status & 0x0F) == 9);
        const int key = e.data[0];
        const bool on = (e.status & 0xF0) == 0x90 && e.data[1] > 0;
        REQUIRE((on || (e.status & 0xF0) == 0x80 || (e.status & 0xF0) == 0x90));
        if (on) {
            REQUIRE(open[size_t(key)] < 0);
            open[size_t(key)] = int(out.size());
            out.push_back({e.tick, 0, key, e.data[1]});
        } else {
            REQUIRE(open[size_t(key)] >= 0);
            ParsedNote& n = out[size_t(open[size_t(key)])];
            n.off = e.tick;
            REQUIRE(n.off > n.on);
            open[size_t(key)] = -1;
        }
    }
    for (const int o : open)
        REQUIRE(o < 0);
    return out;
}

Pattern pattern(int bars, std::vector<Note> ns, double bpm = 120) {
    Pattern p;
    p.bpm = bpm;
    p.bars = bars;
    p.notes = std::move(ns);
    return p;
}

Note note(double beat, double length, Drum drum, std::uint8_t velocity = 100) {
    Note n;
    n.beat = beat;
    n.length = length;
    n.drum = drum;
    n.velocity = velocity;
    return n;
}

}

TEST_CASE("midi file header and meta events") {
    const Smf smf = parse(toMidiFile(pattern(1, {note(0, 0.25, Drum::Kick)}, 90)));
    CHECK(smf.format == 0);
    CHECK(smf.tracks == 1);
    CHECK(smf.division == 960);

    const Event* tempo = smf.meta(0x51);
    REQUIRE(tempo);
    CHECK(tempo->tick == 0);
    CHECK(tempo->data == std::vector<std::uint8_t>{0x0A, 0x2C, 0x2B}); // 666667 us per quarter

    const Event* sig = smf.meta(0x58);
    REQUIRE(sig);
    CHECK(sig->tick == 0);
    CHECK(sig->data == std::vector<std::uint8_t>{4, 2, 24, 8});

    const Event* name = smf.meta(0x03);
    REQUIRE(name);
    CHECK(name->tick == 0);
    CHECK(std::string(name->data.begin(), name->data.end()) == "Beatbox");

    REQUIRE(smf.events.size() == 6);
    for (size_t i = 0; i < 3; ++i)
        CHECK(smf.events[i].status == 0xFF); // setup precedes notes
}

TEST_CASE("midi file notes, ticks, velocities and length") {
    const auto file = toMidiFile(pattern(2,
                                         {
                                             note(0, 0.25, Drum::Kick, 110),
                                             note(0, 0.25, Drum::ClosedHat, 80),
                                             note(0.5, 0.25, Drum::ClosedHat, 60),
                                             note(1, 0.5, Drum::Snare, 127),
                                             note(4.75, 0.125, Drum::Rim, 1),
                                             note(7.5, 0.25, Drum::Crash, 90),
                                         },
                                         140));
    const Smf smf = parse(file);
    CHECK(endTick(smf) == 2 * 4 * 960);
    CHECK(smf.meta(0x51)->data == std::vector<std::uint8_t>{0x06, 0x8A, 0x1B}); // 428571 us

    const auto ns = notes(smf);
    REQUIRE(ns.size() == 6);
    struct Want {
        std::uint32_t on, off;
        int key, velocity;
    };
    // Same-tick ons are ordered by key.
    const std::array<Want, 6> want{{
        {0, 240, 36, 110},
        {0, 240, 42, 80},
        {480, 720, 42, 60},
        {960, 1440, 38, 127},
        {4560, 4680, 37, 1},
        {7200, 7440, 49, 90},
    }};
    for (size_t i = 0; i < want.size(); ++i) {
        CAPTURE(i);
        CHECK(ns[i].on == want[i].on);
        CHECK(ns[i].off == want[i].off);
        CHECK(ns[i].key == want[i].key);
        CHECK(ns[i].velocity == want[i].velocity);
    }
}

TEST_CASE("empty pattern is a valid file of the full clip length") {
    const Smf smf = parse(toMidiFile(pattern(4, {})));
    CHECK(smf.format == 0);
    CHECK(smf.meta(0x51));
    CHECK(smf.meta(0x58));
    CHECK(notes(smf).empty());
    CHECK(endTick(smf) == 4 * 4 * 960);
}

TEST_CASE("same-pitch notes never overlap") {
    SECTION("flam and long notes are cut at the next hit") {
        const auto ns = notes(parse(toMidiFile(pattern(1, {
                                                              note(1, 1, Drum::Snare),
                                                              note(1.02, 1, Drum::Snare),
                                                              note(1.5, 0.25, Drum::Kick),
                                                          }))));
        REQUIRE(ns.size() == 3);
        CHECK(ns[0].key == 38);
        CHECK(ns[0].on == 960);
        CHECK(ns[0].off == 979); // 1.02 * 960 rounded
        CHECK(ns[1].on == 979);
        CHECK(ns[1].off == 1939);
        CHECK(ns[2].key == 36); // other pitches are unaffected
    }

    SECTION("roll of notes longer than their spacing") {
        std::vector<Note> roll;
        for (int i = 0; i < 32; ++i)
            roll.push_back(note(2 + i / 32.0, 0.25, Drum::Snare, std::uint8_t(40 + i)));
        const auto ns = notes(parse(toMidiFile(pattern(1, roll))));
        REQUIRE(ns.size() == 32);
        for (size_t i = 0; i + 1 < ns.size(); ++i) {
            CHECK(ns[i].on == 1920 + 30 * i);
            CHECK(ns[i].off == ns[i + 1].on);
        }
        CHECK(ns.back().off == ns.back().on + 240);
    }

    SECTION("off precedes on at a shared tick") {
        const Smf smf = parse(toMidiFile(pattern(1, {note(0, 1, Drum::Kick), note(1, 1, Drum::Kick)})));
        std::vector<std::uint8_t> at960;
        for (const Event& e : smf.events)
            if (e.tick == 960 && e.status != 0xFF)
                at960.push_back(std::uint8_t(e.status & 0xF0));
        CHECK(at960 == std::vector<std::uint8_t>{0x80, 0x90});
    }

    SECTION("duplicates at one tick merge, keeping the loudest") {
        const auto ns = notes(parse(toMidiFile(pattern(1, {
                                                              note(0, 0.25, Drum::Kick, 50),
                                                              note(0.0001, 0.5, Drum::Kick, 90),
                                                              note(0, 0.25, Drum::Snare, 70),
                                                          }))));
        REQUIRE(ns.size() == 2);
        CHECK(ns[0].key == 36);
        CHECK(ns[0].velocity == 90);
        CHECK(ns[0].off == 480);
        CHECK(ns[1].key == 38);
    }
}

TEST_CASE("notes stay inside the clip") {
    const Smf smf = parse(toMidiFile(pattern(1, {
                                                    note(3.5, 2, Drum::Crash),         // rings past the end
                                                    note(3.9999999, 0.25, Drum::Kick), // rounds onto the end
                                                    note(1, 0, Drum::Snare, 0),        // zero length, zero velocity
                                                })));
    CHECK(endTick(smf) == 3840);
    const auto ns = notes(smf);
    REQUIRE(ns.size() == 3);
    CHECK(ns[0].key == 38);
    CHECK(ns[0].on == 960);
    CHECK(ns[0].off == 961);
    CHECK(ns[0].velocity == 1);
    CHECK(ns[1].key == 49);
    CHECK(ns[1].off == 3840);
    CHECK(ns[2].key == 36);
    CHECK(ns[2].on == 3839);
    CHECK(ns[2].off == 3840);
}
