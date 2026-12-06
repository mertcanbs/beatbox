#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace beatbox {

// Engine resamples every take to this rate; every stage assumes it.
inline constexpr double kAnalysisRate = 44100.0;

enum class Drum : std::uint8_t { Kick, Snare, Rim, ClosedHat, OpenHat, TomHigh, TomMid, TomLow, Crash };
inline constexpr int kDrumCount = 9;
static_assert(static_cast<int>(Drum::Crash) + 1 == kDrumCount);

// Mono, any rate.
struct Take {
    std::vector<float> samples;
    double sampleRate = 0;
};

// One vocal sound. Times in seconds from the take's first sample.
struct Gesture {
    double onset = 0;
    double end = 0;
    float loudness = 0;         // 0..1, relative to the loudest gesture in the take
    std::vector<double> pulses; // trill pulse times; empty unless rolled
};

inline constexpr int kBandCount = 16;

struct Descriptor {
    float brightness = 0;                  // 0..1, spectral centroid of the body on a log-Hz scale
    float attackBrightness = 0;            // same, first 20 ms
    float noisiness = 0;                   // 0 tonal .. 1 noise
    float voicing = 0;                     // 0..1, pitch confidence
    float pitch = 0;                       // Hz; meaningful when voicing is high
    float attack = 0;                      // s, onset to peak
    float decay = 0;                       // s, peak to -20 dB
    float duration = 0;                    // s
    float lowEnergy = 0;                   // 0..1, share of energy below 200 Hz
    float trillRate = 0;                   // Hz, 0 = none
    std::array<float, kBandCount> bands{}; // log-spaced band energies 80 Hz..12 kHz, unit-normalised
};

// Dissimilarity of two sounds' timbre, >= 0, symmetric, 0 for identical descriptors. Used by Grouper and Profile.
float distance(const Descriptor& a, const Descriptor& b);

struct Voice {
    std::vector<int> gestures; // indices into Analysis::gestures, ascending
    Descriptor centroid;
    int exemplar = 0; // index into Analysis::gestures: the member nearest the centroid
};

enum class Feel : std::uint8_t { Straight, Swing, Triplet };

// 4/4 only.
struct Grid {
    double bpm = 120;
    double origin = 0; // s, time of the first downbeat; may be negative
    int bars = 1;      // whole bars spanned
    Feel feel = Feel::Straight;
    float swing = 0.5f; // position of the off-beat subdivision: 0.5 straight .. 0.67 triplet
    float confidence = 0;
    bool fromHost = false;
};

struct HostTiming {
    double bpm = 120;
    double beatAtStart = 0; // host quarter-note position at the take's first sample
};

struct Analysis {
    double duration = 0;                 // s
    std::vector<Gesture> gestures;       // sorted by onset
    std::vector<Descriptor> descriptors; // parallel to gestures
    std::vector<Voice> voices;           // ordered by first appearance; every gesture in exactly one voice
    Grid grid;
};

struct ArrangeSettings {
    float dial = 0.5f;                          // 0 literal .. 1 produced
    int tempoShift = 0;                         // -1 half, 0 as found, +1 double
    std::vector<std::optional<Drum>> overrides; // per voice, the user's lane reassignments; may be shorter than voices
};

struct Note {
    double beat = 0;   // quarter notes from pattern start, in [0, bars * 4)
    double length = 0; // quarter notes
    Drum drum = Drum::Kick;
    std::uint8_t velocity = 100; // 1..127
    int voice = -1;              // source voice; -1 when implied by the arranger
    int gesture = -1;            // source gesture; -1 when implied. Notes of one roll share it
};

// Always spans bars * 4 beats.
struct Pattern {
    double bpm = 120;
    int bars = 1;
    std::vector<Note> notes;      // sorted by beat
    std::vector<Drum> voiceDrums; // resolved drum per voice
};

}
