// Writes the preview kit to WAV files: each drum at falling velocities, a roll and flam study, and a demo groove at
// three tempos. Then times a dense pattern.
//
//   beatbox_preview_demo [output directory = preview-demo] [sample rate = 48000]

#include "preview/preview_kit.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace beatbox;

namespace {

struct Hit {
    double time; // s
    Drum drum;
    int velocity;
};

struct Stereo {
    std::vector<float> left, right;
};

Stereo render(const std::vector<Hit>& hits, double seconds, double rate) {
    PreviewKit kit;
    kit.prepare(rate);
    const auto total = static_cast<int>(seconds * rate);
    Stereo out{std::vector<float>(static_cast<std::size_t>(total)),
               std::vector<float>(static_cast<std::size_t>(total))};
    constexpr int block = 512;
    std::size_t next = 0;
    for (int at = 0; at < total; at += block) {
        const int n = std::min(block, total - at);
        for (; next < hits.size() && hits[next].time * rate < at + n; ++next) {
            const auto offset = static_cast<int>(std::lround(hits[next].time * rate)) - at;
            kit.noteOn(hits[next].drum, hits[next].velocity, std::max(offset, 0));
        }
        float* channels[] = {out.left.data() + at, out.right.data() + at};
        kit.render(channels, 2, n);
    }
    return out;
}

void writeWav(const std::filesystem::path& path, const Stereo& audio, double rate) {
    const auto frames = static_cast<std::uint32_t>(audio.left.size());
    const std::uint32_t dataBytes = frames * 4;
    const auto sampleRate = static_cast<std::uint32_t>(rate);
    std::ofstream file(path, std::ios::binary);
    const auto u32 = [&](std::uint32_t v) { file.write(reinterpret_cast<const char*>(&v), 4); };
    const auto u16 = [&](std::uint16_t v) { file.write(reinterpret_cast<const char*>(&v), 2); };
    file.write("RIFF", 4);
    u32(36 + dataBytes);
    file.write("WAVEfmt ", 8);
    u32(16);
    u16(1); // PCM
    u16(2);
    u32(sampleRate);
    u32(sampleRate * 4);
    u16(4);
    u16(16);
    file.write("data", 4);
    u32(dataBytes);
    for (std::size_t i = 0; i < audio.left.size(); ++i)
        for (const float x : {audio.left[i], audio.right[i]})
            u16(static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(std::clamp(x, -1.0f, 1.0f) * 32767))));
}

void save(const std::filesystem::path& dir, const std::string& name, const std::vector<Hit>& hits, double seconds,
          double rate) {
    const auto start = std::chrono::steady_clock::now();
    const Stereo audio = render(hits, seconds, rate);
    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    float peak = 0;
    for (std::size_t i = 0; i < audio.left.size(); ++i)
        peak = std::max({peak, std::abs(audio.left[i]), std::abs(audio.right[i])});
    writeWav(dir / (name + ".wav"), audio, rate);
    std::printf("%-12s peak %6.1f dBFS, %.2f%% of one core\n", name.c_str(), 20 * std::log10(std::max(peak, 1e-9f)),
                100 * elapsed / seconds);
}

// One bar per entry; steps are sixteenths, fractions allowed (flams, thirty-seconds).
struct Step {
    double step;
    Drum drum;
    int velocity;
};

std::vector<Hit> groove(double bpm) {
    using enum Drum;
    const double sixteenth = 60 / bpm / 4;
    std::vector<std::vector<Step>> bars(9);
    const auto basic = [&](std::vector<Step>& bar, bool openAtEnd) {
        for (int s = 0; s < 16; s += 2)
            bar.push_back({double(s), s == 14 && openAtEnd ? OpenHat : ClosedHat, s % 4 == 0 ? 105 : 72});
        bar.insert(bar.end(), {{0, Kick, 118},
                               {7, Kick, 84},
                               {8, Kick, 110},
                               {4, Snare, 116},
                               {12, Snare, 118},
                               {6, Snare, 26},
                               {9, Snare, 22},
                               {14, Snare, 30},
                               {15, Snare, 24}});
    };
    basic(bars[0], false);
    basic(bars[1], true); // open hat on the last off-beat, choked by the next bar's closed hat
    // Flams on both backbeats.
    for (int s = 0; s < 16; s += 2)
        bars[2].push_back({double(s), ClosedHat, s % 4 == 0 ? 105 : 72});
    bars[2].insert(bars[2].end(), {{0, Kick, 118},
                                   {10, Kick, 100},
                                   {3.82, Snare, 48},
                                   {4, Snare, 116},
                                   {11.82, Snare, 52},
                                   {12, Snare, 120},
                                   {7, Snare, 25},
                                   {15, Snare, 28}});
    // Tom fill.
    bars[3].insert(bars[3].end(), {{0, Kick, 118},
                                   {0, ClosedHat, 100},
                                   {2, ClosedHat, 70},
                                   {2, Snare, 30},
                                   {4, TomHigh, 112},
                                   {5, TomHigh, 88},
                                   {6, TomHigh, 100},
                                   {7, TomMid, 96},
                                   {8, TomMid, 110},
                                   {9, TomMid, 86},
                                   {10, TomLow, 104},
                                   {11, TomLow, 90},
                                   {12, TomLow, 116},
                                   {12, Kick, 100},
                                   {13, TomMid, 92},
                                   {14, Snare, 112},
                                   {14.5, Snare, 96},
                                   {15, Snare, 118},
                                   {15.5, Snare, 108}});
    // Crash, then open hats on the off-beats of two and four, each choked on the next beat.
    bars[4].insert(bars[4].end(), {{0, Crash, 120},
                                   {0, Kick, 122},
                                   {4, Snare, 116},
                                   {8, Kick, 110},
                                   {10, Kick, 96},
                                   {12, Snare, 118},
                                   {6, OpenHat, 92},
                                   {14, OpenHat, 92},
                                   {2, ClosedHat, 80},
                                   {4, ClosedHat, 100},
                                   {8, ClosedHat, 100},
                                   {10, ClosedHat, 80},
                                   {12, ClosedHat, 100},
                                   {11, Snare, 24}});
    // Sixteenth hats with accents and ghost notes.
    for (int s = 0; s < 16; ++s)
        bars[5].push_back({double(s), ClosedHat, s % 4 == 0 ? 110 : s % 2 == 0 ? 80 : 46});
    bars[5].insert(bars[5].end(), {{0, Kick, 118},
                                   {3, Kick, 80},
                                   {6, Kick, 104},
                                   {10, Kick, 112},
                                   {4, Snare, 118},
                                   {12, Snare, 118},
                                   {2, Snare, 24},
                                   {7, Snare, 30},
                                   {9, Snare, 22},
                                   {13, Snare, 26},
                                   {15, Snare, 34}});
    // Half time on the side stick.
    for (int s = 0; s < 16; s += 2)
        bars[6].push_back({double(s), ClosedHat, s % 4 == 0 ? 100 : 66});
    bars[6].insert(bars[6].end(), {{0, Kick, 118}, {10, Kick, 104}, {14, Kick, 86}, {8, Rim, 110}, {3, Rim, 50}});
    // A thirty-second snare roll crescendo into the last crash.
    bars[7].insert(bars[7].end(), {{0, Kick, 118},
                                   {0, ClosedHat, 100},
                                   {2, ClosedHat, 70},
                                   {4, ClosedHat, 100},
                                   {4, Snare, 116},
                                   {6, ClosedHat, 70},
                                   {6, Kick, 100}});
    for (int k = 0; k < 16; ++k)
        bars[7].push_back({8 + k * 0.5, Snare, 30 + k * 6});
    bars[8].insert(bars[8].end(), {{0, Crash, 124}, {0, Kick, 124}});

    std::vector<Hit> hits;
    for (std::size_t b = 0; b < bars.size(); ++b)
        for (const Step& s : bars[b])
            hits.push_back({0.2 + (double(b) * 16 + s.step) * sixteenth, s.drum, s.velocity});
    std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.time < b.time; });
    return hits;
}

}

int main(int argc, char* argv[]) {
    const std::filesystem::path dir = argc > 1 ? argv[1] : "preview-demo";
    const double rate = argc > 2 ? std::stod(argv[2]) : 48000;
    std::filesystem::create_directories(dir);

    const char* names[kDrumCount] = {"kick",     "snare",   "rim",     "closed_hat", "open_hat",
                                     "tom_high", "tom_mid", "tom_low", "crash"};
    for (int d = 0; d < kDrumCount; ++d) {
        const auto drum = static_cast<Drum>(d);
        const double gap = drum == Drum::Crash ? 2.5 : drum == Drum::OpenHat ? 1.0 : 0.6;
        std::vector<Hit> hits;
        for (int k = 0; const int velocity : {127, 100, 75, 50, 30, 15})
            hits.push_back({0.1 + gap * k++, drum, velocity});
        save(dir, names[d], hits, 0.1 + gap * 6 + 1, rate);
    }

    std::vector<Hit> all;
    for (int d = 0; d < kDrumCount; ++d)
        all.push_back({0.1 + 0.5 * d, static_cast<Drum>(d), 110});
    save(dir, "kit", all, 7, rate);

    // Rolls from slow to buzz, then flams, at a medium velocity.
    std::vector<Hit> rolls;
    double t = 0.1;
    for (const double gap : {0.125, 0.0625, 0.04, 0.025}) {
        for (int k = 0; k < 16; ++k)
            rolls.push_back({t + k * gap, Drum::Snare, 70 + (k % 2) * 12});
        t += 16 * gap + 0.4;
    }
    for (int k = 0; k < 4; ++k, t += 0.5) {
        rolls.push_back({t, Drum::Snare, 50});
        rolls.push_back({t + 0.025, Drum::Snare, 118});
    }
    for (int k = 0; k < 16; ++k)
        rolls.push_back({t + k * 0.08, static_cast<Drum>(int(Drum::TomHigh) + k / 6 % 3), 104 - (k % 2) * 14});
    save(dir, "rolls_flams", rolls, t + 2.5, rate);

    for (const double bpm : {85.0, 110.0, 160.0}) {
        const std::vector<Hit> hits = groove(bpm);
        save(dir, "groove_" + std::to_string(int(bpm)), hits, hits.back().time + 3, rate);
    }

    // Every drum on every sixteenth at 160 bpm, thirty-second snares on top.
    std::vector<Hit> dense;
    const double seconds = 60;
    for (double s = 0; s < seconds; s += 60.0 / 160 / 8) {
        dense.push_back({s, Drum::Snare, 90});
        if (std::fmod(s, 60.0 / 160 / 4) < 1e-9)
            for (int d = 0; d < kDrumCount; ++d)
                if (d != int(Drum::Snare))
                    dense.push_back({s, static_cast<Drum>(d), 120});
    }
    const auto start = std::chrono::steady_clock::now();
    const Stereo audio = render(dense, seconds, rate);
    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    float peak = 0;
    for (const float x : audio.left)
        peak = std::max(peak, std::abs(x));
    std::printf("dense pattern: %.0f s rendered in %.3f s (%.2f%% of one core), peak %.3f\n", seconds, elapsed,
                100 * elapsed / seconds, peak);
    return 0;
}
