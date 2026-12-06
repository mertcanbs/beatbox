#include "beatbox/midi.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>

namespace beatbox {

int gmNote(Drum drum) {
    static constexpr std::array<int, kDrumCount> notes{36, 38, 37, 42, 46, 50, 47, 43, 49};
    return notes[static_cast<size_t>(drum)];
}

namespace {

constexpr std::uint32_t kPpq = 960;
constexpr std::uint8_t kNoteOn = 0x99;  // channel 10, GM percussion
constexpr std::uint8_t kNoteOff = 0x89; // sorts before kNoteOn, so an off never cuts a same-tick on
constexpr std::uint8_t kReleaseVelocity = 64;
constexpr std::uint32_t kMaxTick = 0x0FFFFFFF; // largest 4-byte variable-length quantity

struct Hit {
    std::uint32_t on, off;
    std::uint8_t key, velocity;
};

struct Event {
    std::uint32_t tick;
    std::uint8_t status, key, velocity;
};

std::uint32_t toTick(double beat, std::uint32_t lo, std::uint32_t hi) {
    return static_cast<std::uint32_t>(std::llround(std::clamp(beat * kPpq, double(lo), double(hi))));
}

void putVlq(std::vector<std::uint8_t>& out, std::uint32_t v) {
    std::array<std::uint8_t, 4> buf;
    size_t n = 0;
    buf[n++] = std::uint8_t(v & 0x7F);
    while (v >>= 7)
        buf[n++] = std::uint8_t(0x80 | (v & 0x7F));
    while (n)
        out.push_back(buf[--n]);
}

}

std::vector<std::uint8_t> toMidiFile(const Pattern& pattern) {
    const auto bars = static_cast<std::uint32_t>(std::clamp(pattern.bars, 1, int(kMaxTick / (4 * kPpq))));
    const std::uint32_t end = bars * 4 * kPpq;

    std::vector<Hit> hits;
    hits.reserve(pattern.notes.size());
    for (const Note& n : pattern.notes) {
        if (!std::isfinite(n.beat) || static_cast<int>(n.drum) >= kDrumCount)
            continue;
        const std::uint32_t on = toTick(n.beat, 0, end - 1);
        const double length = std::isfinite(n.length) ? std::max(n.length, 0.0) : 0.0;
        hits.push_back({on, toTick(n.beat + length, on + 1, end), std::uint8_t(gmNote(n.drum)),
                        std::clamp<std::uint8_t>(n.velocity, 1, 127)});
    }

    // Per pitch in time order: merge same-tick duplicates, end each note no later than the next one starts.
    std::sort(hits.begin(), hits.end(),
              [](const Hit& a, const Hit& b) { return std::tie(a.key, a.on) < std::tie(b.key, b.on); });
    size_t kept = 0;
    for (size_t i = 0; i < hits.size(); ++i) {
        if (kept && hits[kept - 1].key == hits[i].key && hits[kept - 1].on == hits[i].on) {
            Hit& h = hits[kept - 1];
            h.velocity = std::max(h.velocity, hits[i].velocity);
            h.off = std::max(h.off, hits[i].off);
        } else {
            hits[kept++] = hits[i];
        }
    }
    hits.resize(kept);
    for (size_t i = 0; i + 1 < hits.size(); ++i)
        if (hits[i + 1].key == hits[i].key)
            hits[i].off = std::min(hits[i].off, hits[i + 1].on);

    std::vector<Event> events;
    events.reserve(hits.size() * 2);
    for (const Hit& h : hits) {
        events.push_back({h.on, kNoteOn, h.key, h.velocity});
        events.push_back({h.off, kNoteOff, h.key, kReleaseVelocity});
    }
    std::sort(events.begin(), events.end(), [](const Event& a, const Event& b) {
        return std::tie(a.tick, a.status, a.key) < std::tie(b.tick, b.status, b.key);
    });

    const double bpm = std::isfinite(pattern.bpm) && pattern.bpm > 0 ? pattern.bpm : 120.0;
    const auto tempo =
        static_cast<std::uint32_t>(std::clamp(std::llround(60e6 / bpm), 1LL, 0xFFFFFFLL)); // us per quarter

    std::vector<std::uint8_t> out;
    out.reserve(22 + 30 + events.size() * 8 + 4);
    out.insert(out.end(), {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, std::uint8_t(kPpq >> 8), std::uint8_t(kPpq)});
    out.insert(out.end(), {'M', 'T', 'r', 'k', 0, 0, 0, 0});
    const size_t trackStart = out.size();
    out.insert(out.end(), {0, 0xFF, 0x03, 7, 'B', 'e', 'a', 't', 'b', 'o', 'x'});
    out.insert(out.end(), {0, 0xFF, 0x58, 4, 4, 2, 24, 8}); // 4/4, click every quarter, 8 32nds per quarter
    out.insert(out.end(), {0, 0xFF, 0x51, 3, std::uint8_t(tempo >> 16), std::uint8_t(tempo >> 8), std::uint8_t(tempo)});
    std::uint32_t tick = 0;
    for (const Event& e : events) {
        putVlq(out, e.tick - tick);
        tick = e.tick;
        out.insert(out.end(), {e.status, e.key, e.velocity});
    }
    putVlq(out, end - tick);
    out.insert(out.end(), {0xFF, 0x2F, 0});

    const auto length = static_cast<std::uint32_t>(out.size() - trackStart);
    for (size_t i = 0; i < 4; ++i)
        out[trackStart - 4 + i] = std::uint8_t(length >> (24 - 8 * i));
    return out;
}

}
