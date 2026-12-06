#include "group/grouper.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <vector>

using namespace beatbox;

namespace {

// Platform-independent, unlike std distributions.
class Rng {
public:
    explicit Rng(std::uint32_t seed) : state(seed * 2654435761u + 1) {}
    std::uint32_t next() {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }
    float uniform(float amplitude) { return amplitude * (static_cast<float>(next() >> 8) / 8388608.0f - 1.0f); }

private:
    std::uint32_t state;
};

// Sound k of `count`: every timbre field differs from every other sound's by at least one level step (a step coprime
// to count permutes the levels), and band energy peaks in a disjoint place.
Descriptor prototype(int k, int count) {
    const auto level = [&](int step) {
        return 0.05f + 0.9f * static_cast<float>((k * step) % count) / static_cast<float>(count - 1);
    };
    const int steps[] = {1, count - 1, count == 10 ? 3 : 2, count == 10 ? 7 : 3};
    Descriptor d;
    d.brightness = level(steps[0]);
    d.attackBrightness = level(steps[0]);
    d.noisiness = level(steps[1]);
    d.voicing = level(steps[2]);
    d.lowEnergy = level(steps[3]);
    d.pitch = 100.0f + 50.0f * static_cast<float>(k);
    d.attack = 0.005f;
    d.decay = 0.05f + 0.02f * static_cast<float>(k);
    d.duration = 0.1f;
    const auto centre = static_cast<size_t>(count <= 5 ? 1 + 3 * k : k);
    d.bands[centre] = count <= 5 ? 0.6f : 1.0f;
    if (count <= 5)
        d.bands[centre - 1] = d.bands[centre + 1] = 0.2f;
    return d;
}

Descriptor jittered(Descriptor d, Rng& rng, float amplitude) {
    for (float* f : {&d.brightness, &d.attackBrightness, &d.noisiness, &d.voicing, &d.lowEnergy})
        *f = std::clamp(*f + rng.uniform(amplitude), 0.0f, 1.0f);
    for (float& b : d.bands)
        b = std::max(0.0f, b + rng.uniform(amplitude));
    return d;
}

struct Cloud {
    std::vector<Descriptor> descriptors;
    std::vector<std::vector<int>> voices; // expected, ordered by first appearance
};

Cloud cloud(const std::vector<int>& labels, int count, float jitter, std::uint32_t seed) {
    Rng rng(seed);
    Cloud c;
    std::vector<int> voiceOf(static_cast<size_t>(count), -1);
    for (size_t i = 0; i < labels.size(); ++i) {
        const int label = labels[i];
        c.descriptors.push_back(jittered(prototype(label, count), rng, jitter));
        int& v = voiceOf[static_cast<size_t>(label)];
        if (v < 0) {
            v = static_cast<int>(c.voices.size());
            c.voices.emplace_back();
        }
        c.voices[static_cast<size_t>(v)].push_back(static_cast<int>(i));
    }
    return c;
}

std::vector<int> randomLabels(int groups, size_t n, std::uint32_t seed) {
    Rng rng(seed);
    std::vector<int> labels(n);
    for (size_t i = 0; i < n; ++i)
        labels[i] = i < static_cast<size_t>(groups) ? static_cast<int>(i)
                                                    : static_cast<int>(rng.next() % static_cast<std::uint32_t>(groups));
    std::swap(labels[0], labels[static_cast<size_t>(groups) - 1]); // first appearance differs from label order
    return labels;
}

std::vector<std::vector<int>> members(const std::vector<Voice>& voices) {
    std::vector<std::vector<int>> out;
    for (const Voice& v : voices)
        out.push_back(v.gestures);
    return out;
}

void checkInvariants(const std::vector<Voice>& voices, size_t n) {
    std::vector<int> seen(n, 0);
    int lastFirst = -1;
    for (const Voice& v : voices) {
        REQUIRE(!v.gestures.empty());
        CHECK(std::is_sorted(v.gestures.begin(), v.gestures.end()));
        CHECK(v.gestures.front() > lastFirst);
        lastFirst = v.gestures.front();
        CHECK(std::find(v.gestures.begin(), v.gestures.end(), v.exemplar) != v.gestures.end());
        for (const int g : v.gestures)
            ++seen[static_cast<size_t>(g)];
    }
    CHECK(std::all_of(seen.begin(), seen.end(), [](int s) { return s == 1; }));
}

}

TEST_CASE("grouper: empty input") { CHECK(makeGrouper()->group({}).empty()); }

TEST_CASE("grouper: one gesture") {
    const Descriptor d = prototype(2, 5);
    const auto voices = makeGrouper()->group(std::vector{d});
    REQUIRE(voices.size() == 1);
    CHECK(voices[0].gestures == std::vector{0});
    CHECK(voices[0].exemplar == 0);
    CHECK(distance(voices[0].centroid, d) == 0.0f);
}

TEST_CASE("grouper: two gestures") {
    const auto grouper = makeGrouper();
    CHECK(grouper->group(cloud({0, 1}, 5, 0.01f, 1).descriptors).size() == 2);
    CHECK(grouper->group(cloud({3, 3}, 5, 0.01f, 2).descriptors).size() == 1);
}

TEST_CASE("grouper: well-separated groups are recovered exactly") {
    const auto grouper = makeGrouper();
    for (const int groups : {1, 2, 3, 5})
        for (const size_t n : {size_t{5}, size_t{12}, size_t{40}}) {
            if (n < static_cast<size_t>(groups))
                continue;
            const auto seed = static_cast<std::uint32_t>(groups * 100 + n);
            const Cloud c = cloud(randomLabels(groups, n, seed), 5, 0.02f, seed);
            const auto voices = grouper->group(c.descriptors);
            INFO("groups " << groups << ", gestures " << n);
            checkInvariants(voices, n);
            CHECK(members(voices) == c.voices);
        }
}

TEST_CASE("grouper: jitter within a group does not split it") {
    const auto grouper = makeGrouper();
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        INFO("seed " << seed);
        CHECK(grouper->group(cloud(std::vector<int>(24, 1), 5, 0.04f, seed).descriptors).size() == 1);
        const Cloud c = cloud(randomLabels(3, 30, seed), 5, 0.04f, seed);
        CHECK(members(grouper->group(c.descriptors)) == c.voices);
    }
}

TEST_CASE("grouper: a single distinct sound keeps its own voice") {
    std::vector<int> labels{4}; // one crash, then a kick and snare groove
    for (int i = 0; i < 16; ++i)
        labels.push_back(i % 4 == 2 ? 1 : 0);
    const Cloud c = cloud(labels, 5, 0.03f, 7);
    const auto voices = makeGrouper()->group(c.descriptors);
    REQUIRE(voices.size() == 3);
    CHECK(voices[0].gestures == std::vector{0});
    CHECK(members(voices) == c.voices);
}

TEST_CASE("grouper: never more than maxVoices") {
    std::vector<int> labels;
    for (int i = 0; i < 30; ++i)
        labels.push_back(i % 10);
    const Cloud c = cloud(labels, 10, 0.01f, 3);
    const auto voices = makeGrouper()->group(c.descriptors);
    checkInvariants(voices, labels.size());
    CHECK(voices.size() == 8);

    GrouperConfig config;
    config.maxVoices = 10;
    CHECK(members(makeGrouper(config)->group(c.descriptors)) == c.voices);
}

TEST_CASE("grouper: centroid is the mean, exemplar the member nearest it") {
    Descriptor a = prototype(0, 5), b = a, far = prototype(3, 5);
    a.brightness -= 0.03f;
    b.brightness += 0.01f;
    Descriptor mid = a;
    mid.brightness = (a.brightness + b.brightness + mid.brightness) / 3 + 0.001f;
    const auto voices = makeGrouper()->group(std::vector{a, far, b, mid});
    REQUIRE(voices.size() == 2);
    CHECK(voices[0].gestures == std::vector{0, 2, 3});
    CHECK(voices[0].exemplar == 3);
    CHECK(voices[0].centroid.brightness == Catch::Approx((a.brightness + b.brightness + mid.brightness) / 3));
    CHECK(voices[0].centroid.decay == Catch::Approx(a.decay));
    CHECK(voices[1].gestures == std::vector{1});
    CHECK(voices[1].exemplar == 1);
}

TEST_CASE("grouper: deterministic") {
    const Cloud c = cloud(randomLabels(4, 60, 9), 5, 0.05f, 9);
    const auto first = makeGrouper()->group(c.descriptors);
    for (int i = 0; i < 3; ++i) {
        const auto again = makeGrouper()->group(c.descriptors);
        REQUIRE(again.size() == first.size());
        for (size_t v = 0; v < first.size(); ++v) {
            CHECK(again[v].gestures == first[v].gestures);
            CHECK(again[v].exemplar == first[v].exemplar);
            CHECK(distance(again[v].centroid, first[v].centroid) == 0.0f);
        }
    }

    std::vector<Descriptor> same(6, prototype(1, 5)); // exact ties
    const auto tied = makeGrouper()->group(same);
    REQUIRE(tied.size() == 1);
    CHECK(tied[0].exemplar == 0);
}

TEST_CASE("grouper: 500 gestures") {
    const Cloud c = cloud(randomLabels(4, 500, 11), 5, 0.03f, 11);
    const auto voices = makeGrouper()->group(c.descriptors);
    checkInvariants(voices, 500);
    CHECK(members(voices) == c.voices);
}
