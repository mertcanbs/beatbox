#include "segment/segmenter.h"

#include "dsp/db.h"

#include <algorithm>
#include <cmath>

namespace beatbox {

namespace {

// Stub: energy-threshold onsets with hysteresis, frame resolution, no trills.
class EnergySegmenter final : public Segmenter {
public:
    explicit EnergySegmenter(const SegmenterConfig& c) : config(c) {}

    std::vector<Gesture> segment(std::span<const float> audio) const override {
        const auto hop = std::max<size_t>(1, static_cast<size_t>(config.frameSeconds * kAnalysisRate));
        const size_t frames = audio.size() / hop;
        std::vector<float> db(frames);
        float maxDb = kSilenceDb;
        for (size_t f = 0; f < frames; ++f) {
            double sum = 0;
            for (size_t i = f * hop, e = i + hop; i < e; ++i)
                sum += static_cast<double>(audio[i]) * audio[i];
            db[f] = powerToDb(static_cast<float>(sum / static_cast<double>(hop)));
            maxDb = std::max(maxDb, db[f]);
        }

        const float on = std::max(maxDb + config.onDb, config.floorDb);
        const float off = std::max(maxDb + config.offDb, config.floorDb);
        const double frameTime = static_cast<double>(hop) / kAnalysisRate;
        std::vector<Gesture> gestures;
        std::vector<float> peaks;
        bool inside = false;
        for (size_t f = 0; f < frames; ++f) {
            const double t = static_cast<double>(f) * frameTime;
            if (!inside) {
                if (db[f] > on) {
                    gestures.push_back({t, t, 0, {}});
                    peaks.push_back(db[f]);
                    inside = true;
                }
            } else if (db[f] < off) {
                gestures.back().end = t;
                inside = false;
            } else {
                peaks.back() = std::max(peaks.back(), db[f]);
            }
        }
        if (inside)
            gestures.back().end = static_cast<double>(frames) * frameTime;

        const float loudest = peaks.empty() ? 0 : *std::max_element(peaks.begin(), peaks.end());
        for (size_t g = 0; g < gestures.size(); ++g)
            gestures[g].loudness = dbToAmp(peaks[g] - loudest);
        return gestures;
    }

private:
    SegmenterConfig config;
};

}

std::unique_ptr<Segmenter> makeSegmenter(const SegmenterConfig& config) {
    return std::make_unique<EnergySegmenter>(config);
}

std::unique_ptr<Segmenter> makeSegmenter() { return makeSegmenter(SegmenterConfig{}); }

}
