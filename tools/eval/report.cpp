#include "report.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace beatbox::eval {

namespace {

constexpr std::pair<Suspect, const char*> kSuspectNames[]{
    {kSegment, "seg"}, {kRoll, "roll"}, {kGroup, "grp"}, {kInterpret, "int"}, {kTempo, "tmp"}, {kOctave, "oct"},
};

std::string suspectList(unsigned s) {
    std::string out;
    for (const auto& [bit, name] : kSuspectNames)
        if (s & bit) {
            if (!out.empty())
                out += ' ';
            out += name;
        }
    return out;
}

double ratio(int a, int b) { return b > 0 ? double(a) / b : 0; }

std::string percent(int a, int b) {
    char buf[16];
    if (b <= 0)
        return "-";
    std::snprintf(buf, sizeof buf, "%.0f%%", 100 * ratio(a, b));
    return buf;
}

std::string signedInt(int v) {
    char buf[16];
    std::snprintf(buf, sizeof buf, v ? "%+d" : "0", v);
    return buf;
}

std::string rollCell(const RollCounts& r) {
    if (r.labelled == 0 && r.detected == 0)
        return "-";
    char buf[32];
    const int extra = r.detected - r.hits;
    std::snprintf(buf, sizeof buf, extra ? "%d/%d +%d" : "%d/%d", r.hits, r.labelled, extra);
    return buf;
}

int knownLabels(const TakeResult& r) {
    return static_cast<int>(std::count_if(r.labels.begin(), r.labels.end(), [](int l) { return l >= 0; }));
}

struct Summary {
    int takes = 0, failed = 0, labelled = 0, detected = 0, exactCount = 0, absDiff = 0, drum = 0, best = 0;
    int unknown = 0, inexact = 0;
    RollCounts rolls;
    int tempoTakes = 0, strictOk = 0, octaveOk = 0;
    double medianAbsErr = 0;
};

Summary summarize(const std::vector<TakeResult>& results) {
    Summary s;
    std::vector<double> errors;
    for (const TakeResult& r : results) {
        if (!r.error.empty()) {
            ++s.failed;
            continue;
        }
        ++s.takes;
        const int lab = static_cast<int>(r.labels.size()), det = static_cast<int>(r.detected.size());
        s.labelled += lab;
        s.detected += det;
        s.exactCount += lab == det;
        s.absDiff += std::abs(det - lab);
        s.drum += r.actual.matches;
        s.best += r.best.alignment.matches;
        s.unknown += lab - knownLabels(r);
        s.inexact += !r.best.exact;
        s.rolls.hits += r.rolls.hits;
        s.rolls.labelled += r.rolls.labelled;
        s.rolls.detected += r.rolls.detected;
        if (r.tempo) {
            ++s.tempoTakes;
            s.strictOk += std::abs(r.tempo->strict) <= kTempoTolerance;
            s.octaveOk += r.tempo->octave <= kTempoTolerance;
            errors.push_back(std::abs(r.tempo->strict));
        }
    }
    if (!errors.empty()) {
        const auto mid = errors.begin() + std::ptrdiff_t(errors.size() / 2);
        std::nth_element(errors.begin(), mid, errors.end());
        s.medianAbsErr = *mid;
    }
    return s;
}

}

TakeResult evaluate(const TakeSpec& spec, const Engine& engine, const ArrangeSettings& settings) {
    TakeResult r;
    r.spec = &spec;
    Take take;
    if (!readWav(spec.wav, take, r.error))
        return r;
    r.analysis = engine.analyze(take);
    r.pattern = engine.arrange(r.analysis, settings, Profile{});

    const size_t n = r.analysis.gestures.size();
    r.voiceOf.assign(n, -1);
    for (size_t v = 0; v < r.analysis.voices.size(); ++v)
        for (const int g : r.analysis.voices[v].gestures)
            if (g >= 0 && size_t(g) < n)
                r.voiceOf[size_t(g)] = static_cast<int>(v);
    std::vector<int> voiceDrums(r.pattern.voiceDrums.size());
    for (size_t v = 0; v < voiceDrums.size(); ++v)
        voiceDrums[v] = static_cast<int>(r.pattern.voiceDrums[v]);
    r.detected.resize(n);
    for (size_t g = 0; g < n; ++g) {
        const int v = r.voiceOf[g];
        r.detected[g] = v >= 0 && size_t(v) < voiceDrums.size() ? voiceDrums[size_t(v)] : kNoDrum;
    }

    r.labels.reserve(spec.labels.size());
    std::vector<bool> labelledRolls, detectedRolls;
    for (const Label& l : spec.labels) {
        r.labels.push_back(l.drum);
        labelledRolls.push_back(l.roll);
    }
    for (const Gesture& g : r.analysis.gestures)
        detectedRolls.push_back(!g.pulses.empty());

    r.actual = align(r.labels, r.detected);
    r.best = bestRelabelling(r.labels, r.voiceOf, voiceDrums);
    // Rolls are a segmentation matter, so they are paired through the interpretation-free alignment.
    r.rolls = countRolls(r.best.alignment, labelledRolls, detectedRolls);
    if (spec.bpm)
        r.tempo = tempoError(r.analysis.grid.bpm, *spec.bpm);

    const int lab = static_cast<int>(r.labels.size()), det = static_cast<int>(n);
    if (lab != det)
        r.suspects |= kSegment;
    if (r.rolls.hits < r.rolls.labelled || r.rolls.hits < r.rolls.detected)
        r.suspects |= kRoll;
    if (r.best.alignment.matches < std::min(knownLabels(r), det))
        r.suspects |= kGroup;
    if (r.actual.matches < r.best.alignment.matches)
        r.suspects |= kInterpret;
    if (r.tempo && r.tempo->octave > kTempoTolerance)
        r.suspects |= kTempo;
    else if (r.tempo && std::abs(r.tempo->strict) > kTempoTolerance)
        r.suspects |= kOctave;
    return r;
}

void printTable(std::FILE* out, const std::vector<TakeResult>& results) {
    int idWidth = 4;
    for (const TakeResult& r : results)
        idWidth = std::max(idWidth, static_cast<int>(r.spec->id.size()));
    const char* row = "%-*s %4s %4s %4s %6s %5s %5s %-8s %5s %6s %7s  %s\n";
    std::fprintf(out, row, idWidth, "take", "lab", "det", "diff", "voices", "drum", "best", "rolls", "bpm", "found",
                 "err", "suspect");
    char bpm[16], found[16], err[16];
    for (const TakeResult& r : results) {
        if (!r.error.empty()) {
            std::fprintf(out, "%-*s error: %s\n", idWidth, r.spec->id.c_str(), r.error.c_str());
            continue;
        }
        const int lab = static_cast<int>(r.labels.size()), det = static_cast<int>(r.detected.size());
        std::snprintf(found, sizeof found, "%.1f", r.analysis.grid.bpm);
        if (r.tempo) {
            std::snprintf(bpm, sizeof bpm, "%g", *r.spec->bpm);
            std::snprintf(err, sizeof err, "%+.1f%%", 100 * r.tempo->strict);
        } else {
            std::snprintf(bpm, sizeof bpm, "-");
            std::snprintf(err, sizeof err, "-");
        }
        std::fprintf(out, row, idWidth, r.spec->id.c_str(), std::to_string(lab).c_str(), std::to_string(det).c_str(),
                     signedInt(det - lab).c_str(), std::to_string(r.analysis.voices.size()).c_str(),
                     percent(r.actual.matches, lab).c_str(), percent(r.best.alignment.matches, lab).c_str(),
                     rollCell(r.rolls).c_str(), bpm, found, err, suspectList(r.suspects).c_str());
    }

    const Summary s = summarize(results);
    std::fprintf(out, row, idWidth, "all", std::to_string(s.labelled).c_str(), std::to_string(s.detected).c_str(),
                 signedInt(s.detected - s.labelled).c_str(), "", percent(s.drum, s.labelled).c_str(),
                 percent(s.best, s.labelled).c_str(), rollCell(s.rolls).c_str(), "", "", "", "");

    std::fprintf(out, "\n%d takes", s.takes);
    if (s.failed)
        std::fprintf(out, ", %d unreadable", s.failed);
    std::fprintf(out, "\nsounds     %d detected / %d labelled; exact on %d/%d takes; mean |diff| %.2f\n", s.detected,
                 s.labelled, s.exactCount, s.takes, s.takes ? double(s.absDiff) / s.takes : 0.0);
    std::fprintf(out, "drums      accuracy %.1f%%, best case %.1f%% (interpretation gap %.1f pts)\n",
                 100 * ratio(s.drum, s.labelled), 100 * ratio(s.best, s.labelled),
                 100 * (ratio(s.best, s.labelled) - ratio(s.drum, s.labelled)));
    if (s.unknown)
        std::fprintf(out, "           %d labelled sounds have unknown tokens and never match\n", s.unknown);
    if (s.inexact)
        std::fprintf(out, "           best case is a local optimum on %d takes (too many voices to search)\n",
                     s.inexact);
    std::fprintf(out, "rolls      precision %s (%d/%d), recall %s (%d/%d)\n",
                 percent(s.rolls.hits, s.rolls.detected).c_str(), s.rolls.hits, s.rolls.detected,
                 percent(s.rolls.hits, s.rolls.labelled).c_str(), s.rolls.hits, s.rolls.labelled);
    if (s.tempoTakes)
        std::fprintf(out, "tempo      within %.0f%%: %d/%d strict, %d/%d allowing 1/2x 2x; median |err| %.1f%%\n",
                     100 * kTempoTolerance, s.strictOk, s.tempoTakes, s.octaveOk, s.tempoTakes, 100 * s.medianAbsErr);
    else
        std::fprintf(out, "tempo      no take has a bpm\n");
    std::fprintf(out, "suspect    seg: sound count (Segmenter)  roll: rolls (Segmenter)  grp: wrong after best "
                      "relabelling (Describer, Grouper)\n           int: best case beats the engine (Interpreter, "
                      "prior)  tmp: tempo (Rhythm)  oct: tempo off by 1/2x or 2x (Rhythm)\n");
}

void printDetail(std::FILE* out, const TakeResult& r) {
    const TakeSpec& spec = *r.spec;
    std::fprintf(out, "\n%s", spec.id.c_str());
    if (!spec.said.empty())
        std::fprintf(out, "  \"%s\"", spec.said.c_str());
    if (!r.error.empty()) {
        std::fprintf(out, "\n  error: %s\n", r.error.c_str());
        return;
    }
    std::fprintf(out, "  found %.1f bpm", r.analysis.grid.bpm);
    if (r.tempo)
        std::fprintf(out, " (labelled %g, %+.1f%%)", *spec.bpm, 100 * r.tempo->strict);
    std::fprintf(out, "  %s\n  voices:", suspectList(r.suspects).c_str());
    for (size_t v = 0; v < r.analysis.voices.size(); ++v) {
        const int drum = v < r.pattern.voiceDrums.size() ? int(r.pattern.voiceDrums[v]) : kNoDrum;
        const int best = v < r.best.voiceDrums.size() ? r.best.voiceDrums[v] : kNoDrum;
        std::fprintf(out, "  v%zu=%s", v, std::string(drumToken(drum)).c_str());
        if (best != drum)
            std::fprintf(out, "(best %s)", std::string(drumToken(best)).c_str());
        std::fprintf(out, " x%zu", r.analysis.voices[v].gestures.size());
    }
    // Rows follow the engine's alignment; "best" is the relabelled drum, and whether the best-case alignment matches
    // it.
    std::vector<bool> bestMatched(r.detected.size());
    for (const Step& s : r.best.alignment.steps)
        if (s.op == Op::Match)
            bestMatched[size_t(s.detected)] = true;
    std::fprintf(out, "\n  %4s %-6s %7s %6s %5s %5s %4s %-6s %s\n", "#", "label", "onset", "ms", "loud", "voice",
                 "drum", "result", "best");
    for (const Step& s : r.actual.steps) {
        char index[8] = "-", label[16] = "-", onset[16] = "-", len[16] = "-", loud[16] = "-", voice[8] = "-";
        std::string drum = "-", best = "-";
        if (s.label >= 0) {
            std::snprintf(index, sizeof index, "%d", s.label + 1);
            std::snprintf(label, sizeof label, "%s", spec.tokens[size_t(s.label)].c_str());
        }
        if (s.detected >= 0) {
            const auto d = size_t(s.detected);
            const Gesture& g = r.analysis.gestures[d];
            const char* roll = g.pulses.empty() ? "" : "~";
            std::snprintf(onset, sizeof onset, "%.3f", g.onset);
            std::snprintf(len, sizeof len, "%.0f", 1000 * (g.end - g.onset));
            std::snprintf(loud, sizeof loud, "%.2f", g.loudness);
            const int v = r.voiceOf[d];
            if (v >= 0)
                std::snprintf(voice, sizeof voice, "v%d", v);
            drum = std::string(drumToken(r.detected[d])) + roll;
            if (v >= 0 && size_t(v) < r.best.voiceDrums.size())
                best = std::string(drumToken(r.best.voiceDrums[size_t(v)])) + roll + (bestMatched[d] ? " ok" : " x");
        }
        static constexpr const char* kOps[]{"ok", "SUB", "MISS", "EXTRA"};
        std::fprintf(out, "  %4s %-6s %7s %6s %5s %5s %4s %-*s %s\n", index, label, onset, len, loud, voice,
                     drum.c_str(), s.detected >= 0 ? 6 : 0, kOps[size_t(s.op)], s.detected >= 0 ? best.c_str() : "");
    }
}

std::string toJson(const std::vector<TakeResult>& results, const ArrangeSettings& settings) {
    using Json = nlohmann::ordered_json;
    const auto tokens = [](const auto& drums) {
        Json a = Json::array();
        for (const auto d : drums)
            a.push_back(drumToken(static_cast<int>(d)));
        return a;
    };
    const auto rolls = [](const RollCounts& r) {
        return Json{{"hits", r.hits}, {"labelled", r.labelled}, {"detected", r.detected}};
    };
    Json takes = Json::array();
    for (const TakeResult& r : results) {
        Json t{{"id", r.spec->id}};
        if (!r.error.empty()) {
            t["error"] = r.error;
            takes.push_back(std::move(t));
            continue;
        }
        const int lab = static_cast<int>(r.labels.size());
        Json suspects = Json::array();
        for (const auto& [bit, name] : kSuspectNames)
            if (r.suspects & bit)
                suspects.push_back(name);
        Json steps = Json::array();
        for (const Step& s : r.actual.steps) {
            static constexpr const char* kOps[]{"match", "sub", "miss", "extra"};
            Json step{{"op", kOps[size_t(s.op)]}};
            if (s.label >= 0)
                step["label"] = r.spec->tokens[size_t(s.label)];
            if (s.detected >= 0) {
                const auto d = size_t(s.detected);
                const Gesture& g = r.analysis.gestures[d];
                step["onset"] = g.onset;
                step["end"] = g.end;
                step["loudness"] = g.loudness;
                step["roll"] = !g.pulses.empty();
                step["voice"] = r.voiceOf[d];
                step["drum"] = drumToken(r.detected[d]);
            }
            steps.push_back(std::move(step));
        }
        t["labelled"] = lab;
        t["detected"] = r.detected.size();
        t["voices"] = r.analysis.voices.size();
        t["drumMatches"] = r.actual.matches;
        t["drumAccuracy"] = ratio(r.actual.matches, lab);
        t["bestMatches"] = r.best.alignment.matches;
        t["bestAccuracy"] = ratio(r.best.alignment.matches, lab);
        t["bestExact"] = r.best.exact;
        t["voiceDrums"] = tokens(r.pattern.voiceDrums);
        t["bestVoiceDrums"] = tokens(r.best.voiceDrums);
        t["rolls"] = rolls(r.rolls);
        t["bpm"] = r.spec->bpm ? Json(*r.spec->bpm) : Json(nullptr);
        t["foundBpm"] = r.analysis.grid.bpm;
        if (r.tempo) {
            t["tempoError"] = r.tempo->strict;
            t["tempoOctaveError"] = r.tempo->octave;
        }
        t["suspects"] = std::move(suspects);
        t["alignment"] = std::move(steps);
        takes.push_back(std::move(t));
    }
    const Summary s = summarize(results);
    Json all{
        {"takes", s.takes},
        {"unreadable", s.failed},
        {"labelled", s.labelled},
        {"detected", s.detected},
        {"exactCountTakes", s.exactCount},
        {"meanAbsCountDiff", s.takes ? double(s.absDiff) / s.takes : 0.0},
        {"drumAccuracy", ratio(s.drum, s.labelled)},
        {"bestAccuracy", ratio(s.best, s.labelled)},
        {"rolls", rolls(s.rolls)},
        {"rollPrecision", ratio(s.rolls.hits, s.rolls.detected)},
        {"rollRecall", ratio(s.rolls.hits, s.rolls.labelled)},
        {"tempoTakes", s.tempoTakes},
        {"tempoStrictOk", s.strictOk},
        {"tempoOctaveOk", s.octaveOk},
        {"tempoMedianAbsError", s.medianAbsErr},
    };
    return Json{{"dial", settings.dial},
                {"tempoTolerance", kTempoTolerance},
                {"aggregate", std::move(all)},
                {"takes", std::move(takes)}}
               .dump(2)
           + "\n";
}

}
