#include <beatbox/engine.h>
#include <beatbox/midi.h>
#include <beatbox/profile.h>

#include <catch2/catch_test_macros.hpp>

#include <utility>

using namespace beatbox;

TEST_CASE("general MIDI drum map") {
    CHECK(gmNote(Drum::Kick) == 36);
    CHECK(gmNote(Drum::Rim) == 37);
    CHECK(gmNote(Drum::Snare) == 38);
    CHECK(gmNote(Drum::ClosedHat) == 42);
    CHECK(gmNote(Drum::OpenHat) == 46);
    CHECK(gmNote(Drum::TomHigh) == 50);
    CHECK(gmNote(Drum::TomMid) == 47);
    CHECK(gmNote(Drum::TomLow) == 43);
    CHECK(gmNote(Drum::Crash) == 49);
}

TEST_CASE("profile is a value") {
    Profile a;
    CHECK(a.empty());
    Profile b = a;
    Profile c = std::move(a);
    CHECK(c.empty());
    CHECK(a.empty()); // moved-from stays valid
    a = b;
    a = std::move(c);
    a.clear();
    CHECK(a.empty());
    for (const float m : a.match(Descriptor{}))
        CHECK(m == 0.0f);
    CHECK(Profile::fromJson("not json").empty());
    CHECK(Profile::fromJson(b.toJson()).empty());
}

TEST_CASE("engine is a value") {
    const Engine a;
    const Engine b = a;
    Engine c(Stages{});
    c = b;
    CHECK(c.analyze({}).gestures.empty());
}
