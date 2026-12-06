#include "metrics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace beatbox::eval {

namespace {

// Same order as Drum.
constexpr std::array<std::string_view, kDrumCount> kTokens{"K", "S", "R", "H", "O", "T1", "T2", "T3", "C"};

// Alignments are ranked by one integer key, cost * w - matches, with w > any match count: lower is better.
struct Keyed {
    std::int64_t w;
    std::int64_t step(int l, int d) const { return l >= 0 && l == d ? -1 : w; }
    int cost(std::int64_t key) const { return static_cast<int>((key + w - 1) / w); }
    int matches(std::int64_t key) const { return static_cast<int>(cost(key) * w - key); }
};

std::int64_t score(std::span<const int> labels, std::span<const int> detected, std::vector<std::int64_t>& row) {
    const Keyed k{static_cast<std::int64_t>(labels.size()) + 1};
    const size_t m = detected.size();
    row.resize(m + 1);
    for (size_t j = 0; j <= m; ++j)
        row[j] = static_cast<std::int64_t>(j) * k.w;
    for (size_t i = 0; i < labels.size(); ++i) {
        std::int64_t diag = row[0];
        row[0] += k.w;
        for (size_t j = 1; j <= m; ++j) {
            const std::int64_t up = row[j];
            row[j] = std::min({diag + k.step(labels[i], detected[j - 1]), up + k.w, row[j - 1] + k.w});
            diag = up;
        }
    }
    return row[m];
}

void mapVoices(std::span<const int> voiceOf, std::span<const int> voiceDrums, std::vector<int>& out) {
    out.resize(voiceOf.size());
    for (size_t j = 0; j < voiceOf.size(); ++j)
        out[j] = voiceOf[j] >= 0 ? voiceDrums[static_cast<size_t>(voiceOf[j])] : kNoDrum;
}

}

Label parseToken(std::string_view token) {
    while (!token.empty() && token.front() == ' ')
        token.remove_prefix(1);
    while (!token.empty() && token.back() == ' ')
        token.remove_suffix(1);
    Label label;
    if (!token.empty() && token.back() == '~') {
        label.roll = true;
        token.remove_suffix(1);
    }
    const auto it = std::find(kTokens.begin(), kTokens.end(), token);
    if (it != kTokens.end())
        label.drum = static_cast<int>(it - kTokens.begin());
    return label;
}

std::string_view drumToken(int drum) { return drum >= 0 && drum < kDrumCount ? kTokens[size_t(drum)] : "?"; }

Alignment align(std::span<const int> labels, std::span<const int> detected) {
    const Keyed k{static_cast<std::int64_t>(labels.size()) + 1};
    const size_t n = labels.size(), m = detected.size(), stride = m + 1;
    std::vector<std::int64_t> t((n + 1) * stride);
    for (size_t j = 0; j <= m; ++j)
        t[j] = static_cast<std::int64_t>(j) * k.w;
    for (size_t i = 1; i <= n; ++i) {
        t[i * stride] = static_cast<std::int64_t>(i) * k.w;
        for (size_t j = 1; j <= m; ++j)
            t[i * stride + j] = std::min({t[(i - 1) * stride + j - 1] + k.step(labels[i - 1], detected[j - 1]),
                                          t[(i - 1) * stride + j] + k.w, t[i * stride + j - 1] + k.w});
    }

    Alignment a;
    a.cost = k.cost(t[n * stride + m]);
    a.matches = k.matches(t[n * stride + m]);
    a.steps.reserve(n + m);
    size_t i = n, j = m;
    while (i > 0 || j > 0) {
        const std::int64_t here = t[i * stride + j];
        if (i > 0 && j > 0) {
            const std::int64_t s = k.step(labels[i - 1], detected[j - 1]);
            if (here == t[(i - 1) * stride + j - 1] + s) {
                a.steps.push_back({s < 0 ? Op::Match : Op::Sub, int(i - 1), int(j - 1)});
                --i, --j;
                continue;
            }
        }
        if (i > 0 && here == t[(i - 1) * stride + j] + k.w) {
            a.steps.push_back({Op::Miss, int(i - 1), -1});
            --i;
        } else {
            a.steps.push_back({Op::Extra, -1, int(j - 1)});
            --j;
        }
    }
    std::reverse(a.steps.begin(), a.steps.end());
    return a;
}

Relabelling bestRelabelling(std::span<const int> labels, std::span<const int> voiceOf, std::span<const int> current) {
    const Keyed k{static_cast<std::int64_t>(labels.size()) + 1};
    int voiceCount = static_cast<int>(current.size());
    for (const int v : voiceOf)
        voiceCount = std::max(voiceCount, v + 1);

    std::vector<int> candidates;
    for (const int l : labels)
        if (l >= 0 && std::find(candidates.begin(), candidates.end(), l) == candidates.end())
            candidates.push_back(l);
    std::vector<int> used; // voices that own at least one sound; the others cannot change the score
    for (const int v : voiceOf)
        if (v >= 0 && std::find(used.begin(), used.end(), v) == used.end())
            used.push_back(v);

    Relabelling r;
    r.voiceDrums.assign(current.begin(), current.end());
    r.voiceDrums.resize(size_t(voiceCount), kNoDrum);

    std::vector<int> codes;
    std::vector<std::int64_t> row;
    // More matches first, then lower cost.
    const auto rank = [&](std::span<const int> map) {
        mapVoices(voiceOf, map, codes);
        const std::int64_t key = score(labels, codes, row);
        return std::pair{-k.matches(key), k.cost(key)};
    };
    auto best = rank(r.voiceDrums);

    if (!candidates.empty() && !used.empty()) {
        constexpr double kBudget = 2e8; // DP cells for an exhaustive search
        const double work = std::pow(double(candidates.size()), double(used.size())) * double(labels.size() + 1)
                            * double(voiceOf.size() + 1);
        std::vector<int> map = r.voiceDrums;
        if (work <= kBudget) {
            std::vector<size_t> odometer(used.size(), 0);
            for (const int v : used)
                map[size_t(v)] = candidates[0];
            for (;;) {
                if (const auto s = rank(map); s < best) {
                    best = s;
                    r.voiceDrums = map;
                }
                size_t d = 0;
                for (; d < used.size(); ++d) {
                    if (++odometer[d] < candidates.size()) {
                        map[size_t(used[d])] = candidates[odometer[d]];
                        break;
                    }
                    odometer[d] = 0;
                    map[size_t(used[d])] = candidates[0];
                }
                if (d == used.size())
                    break;
            }
        } else {
            r.exact = false;
            // Second start: each voice takes the label it is most often aligned to under the engine's mapping.
            std::vector<int> majority = r.voiceDrums;
            {
                mapVoices(voiceOf, r.voiceDrums, codes);
                const Alignment a = align(labels, codes);
                std::vector<int> votes(size_t(voiceCount) * kDrumCount, 0);
                for (const Step& s : a.steps)
                    if (s.label >= 0 && s.detected >= 0 && labels[size_t(s.label)] >= 0
                        && voiceOf[size_t(s.detected)] >= 0)
                        ++votes[size_t(voiceOf[size_t(s.detected)]) * kDrumCount + size_t(labels[size_t(s.label)])];
                for (const int v : used) {
                    const auto first = votes.begin() + v * kDrumCount;
                    const auto top = std::max_element(first, first + kDrumCount);
                    if (*top > 0)
                        majority[size_t(v)] = static_cast<int>(top - first);
                }
            }
            for (std::vector<int> start : {r.voiceDrums, majority}) {
                auto s = rank(start);
                for (bool improved = true; improved;) {
                    improved = false;
                    for (const int v : used) {
                        const int keep = start[size_t(v)];
                        for (const int c : candidates) {
                            if (c == keep)
                                continue;
                            start[size_t(v)] = c;
                            if (const auto t = rank(start); t < s) {
                                s = t;
                                improved = true;
                                break;
                            }
                            start[size_t(v)] = keep;
                        }
                    }
                }
                if (s < best) {
                    best = s;
                    r.voiceDrums = start;
                }
            }
        }
    }
    mapVoices(voiceOf, r.voiceDrums, codes);
    r.alignment = align(labels, codes);
    return r;
}

TempoError tempoError(double detected, double reference) {
    TempoError e;
    e.strict = (detected - reference) / reference;
    e.octave = std::abs(e.strict);
    for (const double f : {0.5, 2.0})
        e.octave = std::min(e.octave, std::abs(detected - f * reference) / (f * reference));
    return e;
}

RollCounts countRolls(const Alignment& alignment, const std::vector<bool>& labelled,
                      const std::vector<bool>& detected) {
    RollCounts c;
    c.labelled = static_cast<int>(std::count(labelled.begin(), labelled.end(), true));
    c.detected = static_cast<int>(std::count(detected.begin(), detected.end(), true));
    for (const Step& s : alignment.steps)
        if (s.label >= 0 && s.detected >= 0 && labelled[size_t(s.label)] && detected[size_t(s.detected)])
            ++c.hits;
    return c;
}

}
