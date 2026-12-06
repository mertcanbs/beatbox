#pragma once

#include "metrics.h"
#include "takes.h"

#include "beatbox/engine.h"

#include <cstdio>
#include <optional>
#include <string>
#include <vector>

namespace beatbox::eval {

// The stage each symptom points at.
enum Suspect : unsigned {
    kSegment = 1,   // sound count off: Segmenter
    kRoll = 2,      // roll missed or invented: Segmenter
    kGroup = 4,     // wrong even after the best relabelling: Describer or Grouper
    kInterpret = 8, // right lanes on the wrong drums: Interpreter or prior
    kTempo = 16,    // tempo wrong even allowing 1/2x and 2x: Rhythm
    kOctave = 32,   // tempo right only at 1/2x or 2x: Rhythm
};

struct TakeResult {
    const TakeSpec* spec = nullptr;
    std::string error; // non-empty when the take could not be read
    Analysis analysis;
    Pattern pattern;
    std::vector<int> labels;   // drum per labelled sound
    std::vector<int> voiceOf;  // voice per detected sound, -1 for none
    std::vector<int> detected; // engine's drum per detected sound
    Alignment actual;
    Relabelling best;
    RollCounts rolls;
    std::optional<TempoError> tempo;
    unsigned suspects = 0;
};

TakeResult evaluate(const TakeSpec& spec, const Engine& engine, const ArrangeSettings& settings);

void printTable(std::FILE* out, const std::vector<TakeResult>& results);
void printDetail(std::FILE* out, const TakeResult& result);
std::string toJson(const std::vector<TakeResult>& results, const ArrangeSettings& settings);

}
