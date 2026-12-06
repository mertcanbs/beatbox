#include "arrange/arranger.h"

#include <algorithm>
#include <cmath>

namespace beatbox {

namespace {

// Stub: one note per gesture at its performed time; notes outside the loop are dropped.
class LiteralArranger final : public Arranger {
public:
    explicit LiteralArranger(const ArrangerConfig& c) : config(c) {}

    Pattern arrange(const Analysis& analysis, const Grid& grid, std::span<const Drum> voiceDrums,
                    float) const override {
        Pattern pattern;
        pattern.bpm = grid.bpm;
        pattern.bars = grid.bars;
        const double loopBeats = 4.0 * grid.bars;
        const double beatsPerSecond = grid.bpm / 60;
        for (size_t v = 0; v < analysis.voices.size() && v < voiceDrums.size(); ++v) {
            for (const int g : analysis.voices[v].gestures) {
                const Gesture& gesture = analysis.gestures[static_cast<size_t>(g)];
                const double beat = (gesture.onset - grid.origin) * beatsPerSecond;
                if (beat < 0 || beat >= loopBeats)
                    continue;
                const auto velocity =
                    static_cast<std::uint8_t>(std::clamp(1 + std::lround(gesture.loudness * 126), 1L, 127L));
                pattern.notes.push_back({beat, config.noteLength, voiceDrums[v], velocity, static_cast<int>(v), g});
            }
        }
        std::stable_sort(pattern.notes.begin(), pattern.notes.end(),
                         [](const Note& a, const Note& b) { return a.beat < b.beat; });
        return pattern;
    }

private:
    ArrangerConfig config;
};

}

std::unique_ptr<Arranger> makeArranger(const ArrangerConfig& config) {
    return std::make_unique<LiteralArranger>(config);
}

std::unique_ptr<Arranger> makeArranger() { return makeArranger(ArrangerConfig{}); }

}
