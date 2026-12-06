#pragma once

#include "beatbox/profile.h"
#include "beatbox/types.h"

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace beatbox {

// Stage interfaces. Implementations are const and stateless: safe to call from any thread, same input, same output.
// Audio is mono at kAnalysisRate.

class Segmenter {
public:
    virtual ~Segmenter() = default;
    virtual std::vector<Gesture> segment(std::span<const float> audio) const = 0; // sorted by onset
};

class Describer {
public:
    virtual ~Describer() = default;
    virtual Descriptor describe(std::span<const float> audio, const Gesture& gesture) const = 0; // audio: whole take
};

class Grouper {
public:
    virtual ~Grouper() = default;
    // descriptors parallel to the take's gestures, which are sorted by onset.
    virtual std::vector<Voice> group(std::span<const Descriptor> descriptors) const = 0;
};

class RhythmFinder {
public:
    virtual ~RhythmFinder() = default;
    virtual Grid find(std::span<const Gesture> gestures, double duration, std::optional<HostTiming> host) const = 0;
};

inline constexpr int kStepsPerBar = 16;

// Where one voice sits in the bar, input to the context prior.
struct VoiceContext {
    std::array<float, kStepsPerBar> steps{}; // hits per 16th-note step of the bar, summed over bars
    float hitsPerBar = 0;                    // sum of steps / bars of the pattern
    float fillShare = 0;                     // share of hits in the final half bar of the pattern
};

class ContextPrior {
public:
    virtual ~ContextPrior() = default;
    // log P(drum | context) from where the voice hits, finite, <= 0; exp sums to 1 over drums.
    virtual float voiceScore(Drum drum, const VoiceContext& context) const = 0;
    // log P(a, b) / (P(a) P(b)) of two voices coexisting in a pattern, finite, symmetric; 0 = independent.
    virtual float pairScore(Drum a, Drum b) const = 0;
};

class Interpreter {
public:
    virtual ~Interpreter() = default;
    // One drum per voice. settings.overrides are fixed assignments. grid is tempo-shifted, may differ from
    // analysis.grid.
    virtual std::vector<Drum> interpret(const Analysis& analysis, const Grid& grid, const ArrangeSettings& settings,
                                        const Profile& profile, const ContextPrior& prior) const = 0;
};

class Arranger {
public:
    virtual ~Arranger() = default;
    // Fills bpm, bars and notes; the engine fills voiceDrums. grid is tempo-shifted, may differ from analysis.grid.
    virtual Pattern arrange(const Analysis& analysis, const Grid& grid, std::span<const Drum> voiceDrums,
                            float dial) const = 0;
};

// Default implementations; each is defined in its stage's directory under core/src/.
std::unique_ptr<Segmenter> makeSegmenter();
std::unique_ptr<Describer> makeDescriber();
std::unique_ptr<Grouper> makeGrouper();
std::unique_ptr<RhythmFinder> makeRhythmFinder();
std::unique_ptr<ContextPrior> makeContextPrior();
std::unique_ptr<Interpreter> makeInterpreter();
std::unique_ptr<Arranger> makeArranger();

// Null members are filled with the defaults by Engine, so a test can inject a single stage.
struct Stages {
    std::shared_ptr<const Segmenter> segmenter;
    std::shared_ptr<const Describer> describer;
    std::shared_ptr<const Grouper> grouper;
    std::shared_ptr<const RhythmFinder> rhythm;
    std::shared_ptr<const ContextPrior> prior;
    std::shared_ptr<const Interpreter> interpreter;
    std::shared_ptr<const Arranger> arranger;
};

}
