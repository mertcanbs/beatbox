#include "plugin/support/allocations.h"

#include "preview/preview_kit.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace beatbox;

namespace {

constexpr Drum kAll[] = {Drum::Kick,    Drum::Snare,  Drum::Rim,    Drum::ClosedHat, Drum::OpenHat,
                         Drum::TomHigh, Drum::TomMid, Drum::TomLow, Drum::Crash};

struct Stereo {
    std::vector<float> left, right;
};

Stereo render(PreviewKit& kit, double seconds, double rate, int block = 512) {
    const auto total = static_cast<int>(seconds * rate);
    Stereo out{std::vector<float>(static_cast<std::size_t>(total)),
               std::vector<float>(static_cast<std::size_t>(total))};
    for (int at = 0; at < total; at += block) {
        float* channels[] = {out.left.data() + at, out.right.data() + at};
        kit.render(channels, 2, std::min(block, total - at));
    }
    return out;
}

float peak(const std::vector<float>& x, std::size_t from = 0, std::size_t to = SIZE_MAX) {
    float p = 0;
    for (std::size_t i = from; i < std::min(to, x.size()); ++i)
        p = std::max(p, std::abs(x[i]));
    return p;
}

double rms(const std::vector<float>& x, std::size_t from, std::size_t to) {
    double sum = 0;
    for (std::size_t i = from; i < to; ++i)
        sum += double(x[i]) * x[i];
    return std::sqrt(sum / double(to - from));
}

// Share of energy in the first difference: a crude brightness measure.
double brightness(const std::vector<float>& x, std::size_t to) {
    double energy = 0, slope = 0;
    for (std::size_t i = 1; i < to; ++i) {
        energy += double(x[i]) * x[i];
        slope += double(x[i] - x[i - 1]) * (x[i] - x[i - 1]);
    }
    return slope / energy;
}

bool finite(const Stereo& s) {
    const auto ok = [](float x) { return std::isfinite(x); };
    return std::all_of(s.left.begin(), s.left.end(), ok) && std::all_of(s.right.begin(), s.right.end(), ok);
}

}

TEST_CASE("each preview drum renders finite, audible sound that decays to silence") {
    const double rate = GENERATE(44100.0, 48000.0, 96000.0, 192000.0);
    for (const Drum drum : kAll) {
        CAPTURE(rate, static_cast<int>(drum));
        PreviewKit kit;
        kit.prepare(rate);
        kit.noteOn(drum, 127, 0);
        const Stereo out = render(kit, 12, rate);
        CHECK(finite(out));
        CHECK(peak(out.left) > 0.03f);
        CHECK(peak(out.left) < 0.8f);
        const auto tail = out.left.size() - static_cast<std::size_t>(rate);
        CHECK(peak(out.left, tail) == 0.0f);
        CHECK(kit.activeVoices() == 0);
    }
}

TEST_CASE("preview notes start exactly at their sample offset, also past the end of the block") {
    const double rate = 48000;
    PreviewKit now, later;
    now.prepare(rate);
    later.prepare(rate);
    now.noteOn(Drum::Snare, 100, 0);
    constexpr int offset = 1000; // past the first two 256-sample blocks
    later.noteOn(Drum::Snare, 100, offset);
    const Stereo a = render(now, 1, rate, 256);
    const Stereo b = render(later, 1, rate, 256);
    CHECK(peak(b.left, 0, offset) == 0.0f);
    CHECK(b.left[offset] != 0.0f);
    float worst = 0;
    for (std::size_t i = offset; i < b.left.size(); ++i)
        worst = std::max(worst, std::abs(b.left[i] - a.left[i - offset]));
    CHECK(worst < 1e-4f); // components stop below -90 dB at block-relative times
}

TEST_CASE("a preview closed hat chokes a ringing open hat, whatever order the notes arrive in") {
    const double rate = 48000;
    const auto at = [&](double s) { return static_cast<int>(s * rate); };
    const auto window = [&](const Stereo& s) {
        return rms(s.left, static_cast<std::size_t>(at(0.3)), static_cast<std::size_t>(at(0.6)));
    };

    PreviewKit open;
    open.prepare(rate);
    open.noteOn(Drum::OpenHat, 110, 0);
    const double ringing = window(render(open, 0.7, rate));

    PreviewKit choked;
    choked.prepare(rate);
    choked.noteOn(Drum::ClosedHat, 110, at(0.1));
    choked.noteOn(Drum::OpenHat, 110, 0);
    CHECK(window(render(choked, 0.7, rate)) < 0.03 * ringing);

    // A closed hat before the open one leaves it ringing.
    PreviewKit after;
    after.prepare(rate);
    after.noteOn(Drum::ClosedHat, 110, 0);
    after.noteOn(Drum::OpenHat, 110, at(0.01));
    CHECK(window(render(after, 0.7, rate)) > 0.5 * ringing);
}

TEST_CASE("the preview kit stays below full scale under a dense pattern") {
    const double rate = GENERATE(44100.0, 192000.0);
    const int channels = GENERATE(1, 2);
    CAPTURE(rate, channels);
    PreviewKit kit;
    kit.prepare(rate);
    const double thirtySecond = 60.0 / 180 / 8;
    const auto total = static_cast<int>(5 * rate);
    std::vector<float> left(static_cast<std::size_t>(total)), right(left.size());
    constexpr int block = 480;
    int step = 0;
    for (int at = 0; at < total; at += block) {
        const int n = std::min(block, total - at);
        for (; step * thirtySecond * rate < at + n; ++step) {
            const int offset = static_cast<int>(step * thirtySecond * rate) - at;
            kit.noteOn(Drum::Snare, 127, offset);
            if (step % 2 == 0)
                for (const Drum drum : kAll)
                    kit.noteOn(drum, 127, offset);
        }
        float* out[] = {left.data() + at, right.data() + at};
        kit.render(out, channels, n);
    }
    CHECK(std::all_of(left.begin(), left.end(), [](float x) { return std::isfinite(x); }));
    CHECK(peak(left) < 1.0f);
    CHECK(peak(right) < 1.0f);
    CHECK(peak(left) > 0.5f);
}

TEST_CASE("each preview drum sounds the same at any sample rate") {
    for (const Drum drum : kAll) {
        CAPTURE(static_cast<int>(drum));
        double level[2] = {}, tail[2] = {};
        for (int r = 0; r < 2; ++r) {
            const double rate = r == 0 ? 44100 : 192000;
            PreviewKit kit;
            kit.prepare(rate);
            kit.noteOn(drum, 100, 0);
            const Stereo out = render(kit, 1, rate);
            level[r] = rms(out.left, 0, static_cast<std::size_t>(0.1 * rate));
            tail[r] = rms(out.left, static_cast<std::size_t>(0.1 * rate), static_cast<std::size_t>(0.4 * rate));
        }
        CHECK(std::abs(20 * std::log10(level[1] / level[0])) < 1.0);
        CHECK(std::abs(20 * std::log10(tail[1] / tail[0])) < 1.5);
    }
}

TEST_CASE("velocity shapes preview level and brightness") {
    const double rate = 48000;
    for (const Drum drum : {Drum::Snare, Drum::ClosedHat, Drum::Crash}) {
        CAPTURE(static_cast<int>(drum));
        PreviewKit loud, ghost;
        loud.prepare(rate);
        ghost.prepare(rate);
        loud.noteOn(drum, 120, 0);
        ghost.noteOn(drum, 25, 0);
        const auto n = static_cast<std::size_t>(0.15 * rate);
        const Stereo a = render(loud, 0.2, rate), b = render(ghost, 0.2, rate);
        CHECK(rms(b.left, 0, n) < 0.2 * rms(a.left, 0, n));
        CHECK(brightness(b.left, n) < brightness(a.left, n));
    }
}

TEST_CASE("the preview kit adds the mono mix to a lone channel and scales with level") {
    const double rate = 48000;
    PreviewKit stereo, mono, quiet;
    for (PreviewKit* kit : {&stereo, &mono, &quiet}) {
        kit->prepare(rate);
        kit->noteOn(Drum::TomLow, 100, 0);
        kit->noteOn(Drum::ClosedHat, 90, 100);
    }
    quiet.setLevel(0.25f);
    quiet.reset(); // a reset jumps straight to the new level
    quiet.noteOn(Drum::TomLow, 100, 0);
    quiet.noteOn(Drum::ClosedHat, 90, 100);

    const Stereo s = render(stereo, 0.3, rate), q = render(quiet, 0.3, rate);
    std::vector<float> m(s.left.size(), 0.5f); // render adds
    for (int at = 0; at < static_cast<int>(m.size()); at += 512) {
        float* channels[] = {m.data() + at};
        mono.render(channels, 1, std::min(512, static_cast<int>(m.size()) - at));
    }
    float monoError = 0, levelError = 0;
    for (std::size_t i = 0; i < m.size(); ++i) {
        monoError = std::max(monoError, std::abs(m[i] - 0.5f - 0.5f * (s.left[i] + s.right[i])));
        levelError = std::max(levelError, std::abs(q.left[i] - 0.25f * s.left[i]));
    }
    CHECK(monoError < 1e-6f);
    CHECK(levelError < 1e-6f);
    CHECK(rms(s.left, 0, 4800) > 0.01);
}

TEST_CASE("reset silences the preview kit and drops pending notes") {
    PreviewKit kit;
    kit.prepare(48000);
    kit.noteOn(Drum::Crash, 127, 0);
    kit.noteOn(Drum::Kick, 127, 30000);
    render(kit, 0.1, 48000);
    kit.reset();
    CHECK(kit.activeVoices() == 0);
    CHECK(peak(render(kit, 1, 48000).left) == 0.0f);
}

TEST_CASE("preview noteOn and render never allocate, even when every voice is taken") {
    PreviewKit kit;
    kit.prepare(48000);
    std::vector<float> left(256), right(256);
    float* channels[] = {left.data(), right.data()};
    int count = 0;
    {
        const test::AllocationCounter counter;
        for (int block = 0; block < 400; ++block) {
            for (const Drum drum : kAll)
                kit.noteOn(drum, 30 + block % 97, block % 256);
            kit.render(channels, 2, 256);
        }
        count = counter.count();
    }
    CHECK(count == 0);
    CHECK(kit.activeVoices() == PreviewKit::kVoices);
}
