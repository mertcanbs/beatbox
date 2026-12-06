#include "prior/context_prior.h"

#include "prior/prior_tables.h"

#include <algorithm>
#include <cmath>

namespace beatbox {

namespace {

namespace t = prior_tables;

// NaN and negatives become 0.
float sane(float x, float hi) { return x > 0 ? std::min(x, hi) : 0.0f; }

// Mirrors fill_bin and fill_bucket in tools/prior-builder/build_prior.py.
int fillBin(float share) {
    if (share <= 0.001f)
        return 0;
    if (share >= 0.999f)
        return t::kFillBins - 1;
    return 1 + std::min(static_cast<int>(share * 5), 4);
}

int fillBucket(float bars) {
    if (!(bars >= 1.5f))
        return -1; // one bar: the final half bar is already in the step positions
    return bars < 2.83f ? 0 : bars < 5.66f ? 1 : 2;
}

// Naive Bayes over the drum's base rate, its step positions in an average bar, its hits per bar and its share of
// hits in the final half bar, with weights fitted on held-out data. voiceScore is the log posterior over drums.
class TablePrior final : public ContextPrior {
public:
    explicit TablePrior(const ContextPriorConfig& c) : config(c) {}

    float voiceScore(Drum drum, const VoiceContext& context) const override {
        std::array<float, kStepsPerBar> steps;
        float total = 0;
        for (int s = 0; s < kStepsPerBar; ++s) {
            steps[s] = sane(context.steps[s], 1e6f);
            total += steps[s];
        }

        std::array<float, kDrumCount> ll;
        for (int d = 0; d < kDrumCount; ++d)
            ll[d] = t::kBaseWeight * t::kBaseLog[d];

        if (total > 0) {
            const float perBar = context.hitsPerBar > 0 ? std::clamp(context.hitsPerBar, 1e-3f, 1e4f) : total;
            const float u = std::clamp((std::log2(perBar) - t::kDensityMin) / t::kDensityStep, 0.0f,
                                       static_cast<float>(t::kDensityPoints - 1));
            const int i = std::min(static_cast<int>(u), t::kDensityPoints - 2);
            const float frac = u - static_cast<float>(i);
            const int bucket = fillBucket(total / perBar);
            const int bin = fillBin(sane(context.fillShare, 1));
            for (int d = 0; d < kDrumCount; ++d) {
                float position = 0;
                for (int s = 0; s < kStepsPerBar; ++s)
                    position += steps[s] * t::kStepLog[d][s];
                // Steps summed over bars score as one average bar: repeated bars are not independent evidence.
                ll[d] += t::kStepWeight * perBar * (position / total)
                         + t::kDensityWeight * ((1 - frac) * t::kDensityLog[d][i] + frac * t::kDensityLog[d][i + 1]);
                if (bucket >= 0)
                    ll[d] += t::kFillWeight * t::kFillLog[bucket][d][bin];
            }
        }

        const float top = *std::max_element(ll.begin(), ll.end());
        float sum = 0;
        for (float x : ll)
            sum += std::exp(x - top);
        return ll[static_cast<size_t>(drum)] - top - std::log(sum);
    }

    float pairScore(Drum a, Drum b) const override {
        return a == b ? config.sameDrumPair : t::kPairLog[static_cast<size_t>(a)][static_cast<size_t>(b)];
    }

private:
    ContextPriorConfig config;
};

}

std::unique_ptr<ContextPrior> makeContextPrior(const ContextPriorConfig& config) {
    return std::make_unique<TablePrior>(config);
}

std::unique_ptr<ContextPrior> makeContextPrior() { return makeContextPrior(ContextPriorConfig{}); }

}
