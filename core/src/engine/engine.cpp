#include "beatbox/engine.h"

#include "dsp/resample.h"

#include <algorithm>
#include <utility>

namespace beatbox {

namespace {

template <typename T, typename Make> void fill(std::shared_ptr<const T>& stage, Make make) {
    if (!stage)
        stage = make();
}

// Same bar length in seconds: half tempo halves the bar count, double tempo doubles it.
Grid shiftTempo(Grid grid, int shift) {
    if (shift > 0) {
        grid.bpm *= 2;
        grid.bars *= 2;
    } else if (shift < 0) {
        grid.bpm /= 2;
        grid.bars = (grid.bars + 1) / 2;
    }
    return grid;
}

}

Engine::Engine() : Engine(Stages{}) {}

Engine::Engine(Stages s) : stages(std::move(s)) {
    fill(stages.segmenter, [] { return makeSegmenter(); });
    fill(stages.describer, [] { return makeDescriber(); });
    fill(stages.grouper, [] { return makeGrouper(); });
    fill(stages.rhythm, [] { return makeRhythmFinder(); });
    fill(stages.prior, [] { return makeContextPrior(); });
    fill(stages.interpreter, [] { return makeInterpreter(); });
    fill(stages.arranger, [] { return makeArranger(); });
}

Analysis Engine::analyze(const Take& take, std::optional<HostTiming> host) const {
    Analysis analysis;
    std::vector<float> resampled;
    std::span<const float> audio;
    if (take.sampleRate > 0 && !take.samples.empty()) {
        if (take.sampleRate == kAnalysisRate) {
            audio = take.samples;
        } else {
            resampled = resample(take.samples, take.sampleRate, kAnalysisRate);
            audio = resampled;
        }
    }
    analysis.duration = static_cast<double>(audio.size()) / kAnalysisRate;
    if (!audio.empty()) {
        analysis.gestures = stages.segmenter->segment(audio);
        analysis.descriptors.reserve(analysis.gestures.size());
        for (const Gesture& g : analysis.gestures)
            analysis.descriptors.push_back(stages.describer->describe(audio, g));
        analysis.voices = stages.grouper->group(analysis.descriptors);
    }
    analysis.grid = stages.rhythm->find(analysis.gestures, analysis.duration, host);
    return analysis;
}

Pattern Engine::arrange(const Analysis& analysis, const ArrangeSettings& settings, const Profile& profile) const {
    const Grid grid = shiftTempo(analysis.grid, settings.tempoShift);
    std::vector<Drum> drums = stages.interpreter->interpret(analysis, grid, settings, profile, *stages.prior);
    drums.resize(analysis.voices.size(), Drum::Snare);
    for (size_t v = 0; v < drums.size() && v < settings.overrides.size(); ++v)
        if (settings.overrides[v])
            drums[v] = *settings.overrides[v];
    Pattern pattern = stages.arranger->arrange(analysis, grid, drums, std::clamp(settings.dial, 0.0f, 1.0f));
    pattern.voiceDrums = std::move(drums);
    return pattern;
}

}
