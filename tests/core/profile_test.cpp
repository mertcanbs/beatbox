#include <beatbox/profile.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <random>
#include <string>
#include <utility>

using namespace beatbox;

namespace {

// Four sounds that differ in most timbre fields: one band each, far-apart scalars.
Descriptor sound(int kind) {
    Descriptor d;
    const float x = static_cast<float>(kind) / 3.0f;
    d.brightness = 0.1f + 0.8f * x;
    d.attackBrightness = 0.9f - 0.8f * x;
    d.noisiness = kind % 2 ? 0.9f : 0.1f;
    d.voicing = kind % 2 ? 0.1f : 0.9f;
    d.lowEnergy = 1 - x;
    d.pitch = 100 + 300 * x;
    d.attack = 0.005f;
    d.decay = 0.1f;
    d.duration = 0.15f;
    d.bands[static_cast<size_t>(kind * 5)] = 1;
    return d;
}

const Descriptor kKickish = sound(0);
const Descriptor kSnareish = sound(1);
const Descriptor kTomish = sound(2);
const Descriptor kHattish = sound(3);

// Another rendition of the same sound.
Descriptor jitter(Descriptor d, unsigned seed) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> u(-0.005f, 0.005f);
    d.brightness += u(rng);
    d.attackBrightness += u(rng);
    d.noisiness += u(rng);
    d.voicing += u(rng);
    d.lowEnergy += u(rng);
    for (float& b : d.bands)
        b = std::abs(b + u(rng));
    return d;
}

// A random sound, far from the others with overwhelming probability.
Descriptor randomSound(std::mt19937& rng) {
    std::uniform_real_distribution<float> u(0, 1);
    Descriptor d;
    d.brightness = u(rng);
    d.attackBrightness = u(rng);
    d.noisiness = u(rng);
    d.voicing = u(rng);
    d.lowEnergy = u(rng);
    float norm = 0;
    for (float& b : d.bands) {
        b = u(rng) * u(rng) * u(rng);
        norm += b * b;
    }
    for (float& b : d.bands)
        b /= std::sqrt(norm);
    return d;
}

float at(const std::array<float, kDrumCount>& m, Drum drum) { return m[static_cast<size_t>(drum)]; }

size_t entryCount(const Profile& p) {
    const std::string json = p.toJson();
    size_t n = 0;
    for (size_t i = json.find("\"drum\""); i != std::string::npos; i = json.find("\"drum\"", i + 1))
        ++n;
    return n;
}

}

TEST_CASE("profile test sounds follow the distance convention") {
    const Descriptor all[] = {kKickish, kSnareish, kTomish, kHattish};
    for (size_t i = 0; i < 4; ++i) {
        CHECK(distance(all[i], jitter(all[i], 7)) < 0.2f);
        for (size_t j = i + 1; j < 4; ++j)
            CHECK(distance(all[i], all[j]) > 1.0f);
    }
}

TEST_CASE("profile learns then matches") {
    Profile p;
    p.learn(kSnareish, Drum::Snare);
    CHECK_FALSE(p.empty());

    const auto m = p.match(jitter(kSnareish, 1));
    CHECK(at(m, Drum::Snare) > 0.7f);
    CHECK(at(m, Drum::Snare) <= 1.0f);
    for (int d = 0; d < kDrumCount; ++d)
        if (static_cast<Drum>(d) != Drum::Snare)
            CHECK(m[static_cast<size_t>(d)] == 0.0f);
}

TEST_CASE("profile ignores unfamiliar sounds") {
    Profile p;
    p.learn(kSnareish, Drum::Snare);
    p.learn(kKickish, Drum::Kick);
    for (const float m : p.match(kHattish))
        CHECK(m < 0.01f);
    CHECK(at(p.match(kKickish), Drum::Kick) > 0.7f);
    CHECK(at(p.match(kKickish), Drum::Snare) < 0.01f);
}

TEST_CASE("quiet approvals are modest until they accumulate") {
    Profile p;
    p.learn(kTomish, Drum::TomMid, 0.25f);
    const float once = at(p.match(kTomish), Drum::TomMid);
    CHECK(once > 0.2f);
    CHECK(once < 0.6f);

    float last = once;
    for (unsigned i = 0; i < 6; ++i) {
        p.learn(jitter(kTomish, i), Drum::TomMid, 0.25f);
        const float now = at(p.match(kTomish), Drum::TomMid);
        CHECK(now >= last);
        CHECK(now <= 1.0f);
        last = now;
    }
    CHECK(last > 0.8f);
    CHECK(entryCount(p) == 1); // renditions merged

    // Saturates: a lot of evidence never exceeds 1.
    for (unsigned i = 0; i < 50; ++i)
        p.learn(jitter(kTomish, 100 + i), Drum::TomMid, 1);
    CHECK(at(p.match(kTomish), Drum::TomMid) <= 1.0f);
    CHECK(at(p.match(kTomish), Drum::TomMid) > 0.95f);
}

TEST_CASE("the latest correction wins") {
    Profile p;
    for (unsigned i = 0; i < 10; ++i)
        p.learn(jitter(kSnareish, i), Drum::Snare);
    p.learn(jitter(kSnareish, 50), Drum::TomHigh);
    auto m = p.match(jitter(kSnareish, 51));
    CHECK(at(m, Drum::TomHigh) > 0.7f);
    CHECK(at(m, Drum::TomHigh) > at(m, Drum::Snare));

    p.learn(jitter(kSnareish, 52), Drum::Snare);
    m = p.match(jitter(kSnareish, 53));
    CHECK(at(m, Drum::Snare) > at(m, Drum::TomHigh));

    // Unrelated sounds are untouched by the correction.
    p.learn(kKickish, Drum::Kick);
    p.learn(kKickish, Drum::Snare, 0.25f); // a quiet contradiction weakens, but one is not enough to flip
    CHECK(at(p.match(kKickish), Drum::Snare) > 0.0f);
    CHECK(at(p.match(kKickish), Drum::Kick) > 0.0f);
    CHECK(at(p.match(kSnareish), Drum::Snare) > 0.7f);
}

TEST_CASE("unlearn takes back a lesson") {
    Profile p;
    p.learn(kTomish, Drum::TomMid, 0.25f);
    p.unlearn(kTomish, Drum::TomMid, 0.25f);
    CHECK(p.empty());

    // From an entry it was merged into: what was there before remains.
    p.learn(kSnareish, Drum::Snare);
    const float before = at(p.match(kSnareish), Drum::Snare);
    p.learn(kSnareish, Drum::Snare, 0.25f);
    CHECK(at(p.match(kSnareish), Drum::Snare) > before);
    p.unlearn(kSnareish, Drum::Snare, 0.25f);
    CHECK(at(p.match(kSnareish), Drum::Snare) == before);
    CHECK(entryCount(p) == 1);

    // Nothing to take back: another drum, an unfamiliar sound, an already forgotten lesson, bad input.
    p.unlearn(kSnareish, Drum::Kick, 1);
    p.unlearn(kHattish, Drum::Snare, 1);
    p.unlearn(kSnareish, Drum::Snare, std::nanf(""));
    p.unlearn(kSnareish, Drum::Snare, -1);
    CHECK(at(p.match(kSnareish), Drum::Snare) == before);
    p.clear();
    p.unlearn(kSnareish, Drum::Snare, 1);
    CHECK(p.empty());
}

TEST_CASE("profile merges renditions and caps entries") {
    Profile p;
    for (unsigned i = 0; i < 200; ++i)
        p.learn(jitter(kHattish, i), Drum::ClosedHat, 0.25f);
    CHECK(entryCount(p) == 1);

    // A strongly taught sound outlives a flood of weak, newer ones.
    p.learn(kKickish, Drum::Kick, 4);
    std::mt19937 rng(42);
    Descriptor last;
    for (int i = 0; i < 1000; ++i) {
        last = randomSound(rng);
        p.learn(last, Drum::Crash, 0.25f);
    }
    CHECK(entryCount(p) == 256);
    CHECK(at(p.match(kKickish), Drum::Kick) > 0.9f);
    CHECK(at(p.match(last), Drum::Crash) > 0.3f);
}

TEST_CASE("profile JSON round trip") {
    Profile p;
    p.learn(kKickish, Drum::Kick);
    p.learn(kSnareish, Drum::Snare, 0.25f);
    p.learn(jitter(kSnareish, 3), Drum::Snare, 0.25f);
    p.learn(kHattish, Drum::OpenHat, 2);
    Descriptor odd = kTomish;
    odd.pitch = 123.456789f;
    odd.attack = 1e-7f;
    odd.trillRate = 17.25f;
    p.learn(odd, Drum::TomLow, 0.5f);

    const std::string json = p.toJson();
    const Profile q = Profile::fromJson(json);
    CHECK(q.toJson() == json);
    for (const Descriptor& d : {kKickish, kSnareish, kTomish, kHattish, odd}) {
        const auto a = p.match(d);
        const auto b = q.match(d);
        for (size_t i = 0; i < a.size(); ++i)
            CHECK(std::abs(a[i] - b[i]) < 1e-6f);
    }

    // Learning order survives: the next correction still wins over older entries.
    Profile r = Profile::fromJson(json);
    r.learn(kKickish, Drum::Crash);
    CHECK(at(r.match(kKickish), Drum::Crash) > at(r.match(kKickish), Drum::Kick));

    CHECK(Profile::fromJson(Profile().toJson()).empty());
}

TEST_CASE("profile JSON tolerates unknown fields and order") {
    const std::string json = R"( { "extra" : [1, {"a": null}, "xé\n"], "entries" : [
        {"stamp": 3, "voice": {"bands": [0, 0, 0, 0, 0, 1], "noisiness": 0.9, "brightness": 0.36666667,
         "attackBrightness": 0.63333333, "voicing": 0.1, "lowEnergy": 0.66666667, "future": true},
         "drum": "snare", "weight": 1.0E0},
        {"drum": "cowbell", "weight": 1, "stamp": 4, "voice": {}}
    ], "version" : 1 } )";
    const Profile p = Profile::fromJson(json);
    REQUIRE_FALSE(p.empty());
    CHECK(entryCount(p) == 1); // unknown drum dropped
    CHECK(at(p.match(kSnareish), Drum::Snare) > 0.7f);
}

TEST_CASE("malformed profile JSON gives an empty profile") {
    for (const char* bad :
         {"", " ", "null", "[]", "{}", "{", "}", "not json", R"({"version":1})", R"({"version":2,"entries":[]})",
          R"({"entries":[]})", R"({"version":"1","entries":[]})", R"({"version":1,"entries":{}})",
          R"({"version":1,"entries":[1]})", R"({"version":1,"entries":[]} trailing)", R"({"version":1,"entries":[],})",
          R"({"version":1,"entries":[{"drum":"kick","weight":1,"stamp":1,"voice":{}},]})",
          R"({"version":1 "entries":[]})", R"({"version":01,"entries":[]})"})
        CHECK(Profile::fromJson(bad).empty());

    Profile p;
    p.learn(kKickish, Drum::Kick);
    p.learn(kSnareish, Drum::Snare);
    const std::string good = p.toJson();

    // Every truncation is invalid.
    for (size_t n = 0; n + 2 < good.size(); ++n)
        CHECK(Profile::fromJson(std::string_view(good).substr(0, n)).empty());

    // Out-of-range values drop the entry, not the document.
    std::string negative = good;
    negative.insert(negative.find("\"weight\":") + 9, "-");
    CHECK(entryCount(Profile::fromJson(negative)) == 1);
    std::string huge = good;
    const size_t pitch = huge.find("\"pitch\":") + 8;
    huge.replace(pitch, huge.find(',', pitch) - pitch, "1e999");
    CHECK(entryCount(Profile::fromJson(huge)) == 1);
    CHECK(Profile::fromJson(std::string(100000, '[')).empty());
    CHECK(Profile::fromJson(R"({"version":1,"entries":)" + std::string(100000, '[')).empty());

    // Random mutations never crash or hang.
    std::mt19937 rng(7);
    for (int i = 0; i < 3000; ++i) {
        std::string s = good;
        for (int k = 0; k < 1 + i % 8; ++k)
            s[rng() % s.size()] = static_cast<char>(rng() % 256);
        const Profile q = Profile::fromJson(s);
        for (const float m : q.match(kKickish))
            CHECK((m >= 0.0f && m <= 1.0f));
        (void)q.toJson();
    }
}

TEST_CASE("profile value semantics and bad input") {
    Profile a;
    a.learn(kKickish, Drum::Kick);
    Profile b = a;
    Profile c = std::move(a);
    CHECK(a.empty());
    CHECK_FALSE(b.empty());
    CHECK_FALSE(c.empty());
    for (const float m : a.match(kKickish))
        CHECK(m == 0.0f);
    a.learn(kSnareish, Drum::Snare); // moved-from is usable
    CHECK_FALSE(a.empty());
    c.clear();
    CHECK(c.empty());
    CHECK(c.toJson() == Profile().toJson());

    Profile d;
    d.learn(kKickish, Drum::Kick, 0);
    d.learn(kKickish, Drum::Kick, -1);
    d.learn(kKickish, Drum::Kick, NAN);
    Descriptor broken = kKickish;
    broken.bands[3] = INFINITY;
    d.learn(broken, Drum::Kick);
    CHECK(d.empty());
    b.learn(broken, Drum::Snare);
    for (const float m : b.match(broken))
        CHECK(m == 0.0f);
}
