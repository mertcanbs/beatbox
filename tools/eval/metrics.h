#pragma once

#include "beatbox/types.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace beatbox::eval {

// A sound's drum as an index into Drum; negative codes never match anything (unknown label, voiceless gesture).
inline constexpr int kNoDrum = -1;

struct Label {
    int drum = kNoDrum;
    bool roll = false;
};

Label parseToken(std::string_view token); // "K", "S~", "T2"; unknown tokens give kNoDrum
std::string_view drumToken(int drum);     // "K".."C", "?" for kNoDrum

enum class Op : std::uint8_t { Match, Sub, Miss, Extra }; // Miss: labelled, not detected. Extra: detected, not labelled

struct Step {
    Op op = Op::Match;
    int label = -1;    // index into labels, -1 for Extra
    int detected = -1; // index into detected, -1 for Miss
};

struct Alignment {
    std::vector<Step> steps;
    int cost = 0; // edit distance
    int matches = 0;
};

// Minimum edit distance (unit costs); among equally cheap alignments, the one with most matches.
Alignment align(std::span<const int> labels, std::span<const int> detected);

struct Relabelling {
    std::vector<int> voiceDrums; // best drum per voice
    Alignment alignment;
    bool exact = true; // false when the search space was too large and a local search was used
};

// The voice -> drum mapping (many-to-one) that maximises aligned matches. voiceOf: voice per detected sound, -1 for
// none. current: the engine's mapping, never beaten by the result.
Relabelling bestRelabelling(std::span<const int> labels, std::span<const int> voiceOf, std::span<const int> current);

struct TempoError {
    double strict = 0; // signed, relative: (detected - reference) / reference
    double octave = 0; // unsigned, best of reference x 1/2, 1, 2
};

TempoError tempoError(double detected, double reference);
inline constexpr double kTempoTolerance = 0.04;

struct RollCounts {
    int hits = 0; // labelled rolls aligned to a detected roll
    int labelled = 0;
    int detected = 0;
};

RollCounts countRolls(const Alignment& alignment, const std::vector<bool>& labelled, const std::vector<bool>& detected);

}
