#include "group/grouper.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace beatbox {

namespace {

struct Merge {
    int a = 0, b = 0;
    float height = 0;
};

// Average-linkage dendrogram by nearest-neighbour chain, O(n^2). Merges come out unordered by height; slot a keeps
// the union, so a merge's ids are always members of the clusters it joins.
std::vector<Merge> averageLinkage(std::span<const Descriptor> descriptors) {
    const size_t n = descriptors.size();
    std::vector<float> d(n * n, 0.0f);
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j)
            d[i * n + j] = d[j * n + i] = distance(descriptors[i], descriptors[j]);

    std::vector<int> size(n, 1);
    std::vector<char> active(n, 1);
    std::vector<int> chain;
    chain.reserve(n);
    std::vector<Merge> merges;
    merges.reserve(n - 1);
    size_t first = 0;
    while (merges.size() + 1 < n) {
        if (chain.empty()) {
            while (!active[first])
                ++first;
            chain.push_back(static_cast<int>(first));
        }
        float best = 0;
        for (;;) {
            const auto a = static_cast<size_t>(chain.back());
            const int prev = chain.size() > 1 ? chain[chain.size() - 2] : -1;
            int next = prev;
            best = prev >= 0 ? d[a * n + static_cast<size_t>(prev)] : std::numeric_limits<float>::infinity();
            for (size_t k = 0; k < n; ++k)
                if (active[k] && k != a && d[a * n + k] < best) {
                    best = d[a * n + k];
                    next = static_cast<int>(k);
                }
            if (next == prev)
                break;
            chain.push_back(next);
        }
        const int x = chain.back();
        chain.pop_back();
        const int y = chain.back();
        chain.pop_back();
        const auto i = static_cast<size_t>(std::min(x, y)), j = static_cast<size_t>(std::max(x, y));
        merges.push_back({static_cast<int>(i), static_cast<int>(j), best});

        const float si = static_cast<float>(size[i]), sj = static_cast<float>(size[j]);
        for (size_t k = 0; k < n; ++k)
            if (active[k] && k != i && k != j)
                d[i * n + k] = d[k * n + i] = (si * d[i * n + k] + sj * d[j * n + k]) / (si + sj);
        size[i] += size[j];
        active[j] = 0;
    }
    // Average linkage has no inversions, so height order is a valid merge order; stable keeps ties in build order.
    std::stable_sort(merges.begin(), merges.end(), [](const Merge& l, const Merge& r) { return l.height < r.height; });
    return merges;
}

// Number of merges to apply.
size_t chooseCut(const std::vector<Merge>& merges, size_t n, const GrouperConfig& c) {
    const size_t m = merges.size();
    const auto below = [&](float h) {
        return static_cast<size_t>(
            std::partition_point(merges.begin(), merges.end(), [h](const Merge& x) { return x.height < h; })
            - merges.begin());
    };
    const size_t minVoices = static_cast<size_t>(std::max(c.maxVoices, 1));
    const size_t lo = std::max(below(c.sameBelow), n > minVoices ? n - minVoices : 0);
    const size_t hi = std::max(below(std::nextafter(c.distinctAbove, std::numeric_limits<float>::infinity())), lo);

    size_t cut = lo;
    float bestRatio = -1;
    for (size_t k = lo; k <= hi; ++k) {
        const float under = std::max(k > 0 ? merges[k - 1].height : 0.0f, c.sameBelow);
        const float over = std::min(k < m ? merges[k].height : c.distinctAbove, c.distinctAbove);
        const float ratio = over / under;
        if (ratio > bestRatio) { // strict: ties keep more voices
            bestRatio = ratio;
            cut = k;
        }
    }
    return cut;
}

int find(std::vector<int>& parent, int x) {
    while (parent[static_cast<size_t>(x)] != x)
        x = parent[static_cast<size_t>(x)] = parent[static_cast<size_t>(parent[static_cast<size_t>(x)])];
    return x;
}

class AgglomerativeGrouper final : public Grouper {
public:
    explicit AgglomerativeGrouper(const GrouperConfig& c) : config(c) {}

    std::vector<Voice> group(std::span<const Descriptor> descriptors) const override {
        const size_t n = descriptors.size();
        if (n == 0)
            return {};

        const std::vector<Merge> merges = averageLinkage(descriptors);
        const size_t cut = chooseCut(merges, n, config);
        std::vector<int> parent(n);
        std::iota(parent.begin(), parent.end(), 0);
        for (size_t k = 0; k < cut; ++k)
            parent[static_cast<size_t>(find(parent, merges[k].b))] = find(parent, merges[k].a);

        std::vector<int> voiceOf(n, -1); // by root
        std::vector<Voice> voices;
        voices.reserve(n - cut);
        for (size_t i = 0; i < n; ++i) {
            int& v = voiceOf[static_cast<size_t>(find(parent, static_cast<int>(i)))];
            if (v < 0) {
                v = static_cast<int>(voices.size());
                voices.emplace_back();
            }
            voices[static_cast<size_t>(v)].gestures.push_back(static_cast<int>(i));
        }

        for (Voice& voice : voices) {
            Descriptor& c = voice.centroid;
            for (const int g : voice.gestures) {
                const Descriptor& x = descriptors[static_cast<size_t>(g)];
                c.brightness += x.brightness;
                c.attackBrightness += x.attackBrightness;
                c.noisiness += x.noisiness;
                c.voicing += x.voicing;
                c.pitch += x.pitch;
                c.attack += x.attack;
                c.decay += x.decay;
                c.duration += x.duration;
                c.lowEnergy += x.lowEnergy;
                c.trillRate += x.trillRate;
                for (size_t b = 0; b < c.bands.size(); ++b)
                    c.bands[b] += x.bands[b];
            }
            const float s = 1.0f / static_cast<float>(voice.gestures.size());
            for (float* f : {&c.brightness, &c.attackBrightness, &c.noisiness, &c.voicing, &c.pitch, &c.attack,
                             &c.decay, &c.duration, &c.lowEnergy, &c.trillRate})
                *f *= s;
            for (float& b : c.bands)
                b *= s;

            voice.exemplar = voice.gestures[0];
            float best = std::numeric_limits<float>::infinity();
            for (const int g : voice.gestures)
                if (const float dist = distance(descriptors[static_cast<size_t>(g)], c); dist < best) {
                    best = dist;
                    voice.exemplar = g;
                }
        }
        return voices;
    }

private:
    GrouperConfig config;
};

}

std::unique_ptr<Grouper> makeGrouper(const GrouperConfig& config) {
    return std::make_unique<AgglomerativeGrouper>(config);
}

std::unique_ptr<Grouper> makeGrouper() { return makeGrouper(GrouperConfig{}); }

}
