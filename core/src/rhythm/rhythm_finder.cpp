#include "rhythm/rhythm_finder.h"

#include <algorithm>
#include <cmath>

namespace beatbox {

namespace {

// Stub: fixed tempo from the first onset, or the host's tempo and bar line.
class FixedRhythmFinder final : public RhythmFinder {
public:
    explicit FixedRhythmFinder(const RhythmFinderConfig& c) : config(c) {}

    Grid find(std::span<const Gesture> gestures, double duration, std::optional<HostTiming> host) const override {
        Grid grid;
        if (host && host->bpm > 0) {
            grid.bpm = host->bpm;
            // Last host bar line at or before the take's first sample.
            grid.origin = (4 * std::floor(host->beatAtStart / 4) - host->beatAtStart) * 60 / host->bpm;
            grid.fromHost = true;
        } else {
            grid.bpm = config.fallbackBpm;
            grid.origin = gestures.empty() ? 0 : gestures.front().onset;
        }
        const double barSeconds = 4 * 60 / grid.bpm;
        grid.bars = std::max(1, static_cast<int>(std::ceil((duration - grid.origin) / barSeconds - 1e-9)));
        return grid;
    }

private:
    RhythmFinderConfig config;
};

}

std::unique_ptr<RhythmFinder> makeRhythmFinder(const RhythmFinderConfig& config) {
    return std::make_unique<FixedRhythmFinder>(config);
}

std::unique_ptr<RhythmFinder> makeRhythmFinder() { return makeRhythmFinder(RhythmFinderConfig{}); }

}
