#include "report.h"

#include "beatbox/midi.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

using namespace beatbox;
using namespace beatbox::eval;
namespace fs = std::filesystem;

namespace {

constexpr const char* kUsage = R"(usage: beatbox_eval [options]

Runs the engine over labelled takes from tools/take-recorder and prints how good it is.

  --takes <dir>      directory of take-NNN.wav + take-NNN.json (default testdata/takes)
  --dial <0..1>      arrange dial (default 0, literal)
  --json <file>      write machine-readable results
  --midi-dir <dir>   write each take's pattern as <id>.mid
  --detail <what>    after the table, print the aligned label/detection sequence of: a take id, "fail" (every
                     take with a suspect) or "all". Repeatable.
)";

int usage(const char* error) {
    std::fprintf(stderr, "beatbox_eval: %s\n\n%s", error, kUsage);
    return 2;
}

}

int main(int argc, char** argv) {
    fs::path takesDir = "testdata/takes", jsonPath, midiDir;
    std::vector<std::string> details;
    ArrangeSettings settings;
    settings.dial = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            std::fputs(kUsage, stdout);
            return 0;
        }
        if (i + 1 >= argc)
            return usage(("unknown option or missing value: " + std::string(arg)).c_str());
        const char* value = argv[++i];
        if (arg == "--takes") {
            takesDir = value;
        } else if (arg == "--json") {
            jsonPath = value;
        } else if (arg == "--midi-dir") {
            midiDir = value;
        } else if (arg == "--detail") {
            details.emplace_back(value);
        } else if (arg == "--dial") {
            char* end = nullptr;
            const float dial = std::strtof(value, &end);
            if (end == value || *end || !(dial >= 0 && dial <= 1))
                return usage("--dial takes a number in 0..1");
            settings.dial = dial;
        } else {
            return usage(("unknown option: " + std::string(arg)).c_str());
        }
    }

    std::error_code ec;
    if (!fs::is_directory(takesDir, ec)) {
        std::fprintf(stderr, "beatbox_eval: no takes directory at %s (pass --takes <dir>)\n",
                     takesDir.string().c_str());
        return 2;
    }
    if (!midiDir.empty() && !fs::create_directories(midiDir, ec) && ec) {
        std::fprintf(stderr, "beatbox_eval: cannot create %s\n", midiDir.string().c_str());
        return 1;
    }

    std::vector<std::string> warnings;
    const std::vector<TakeSpec> takes = findTakes(takesDir, warnings);
    for (const std::string& w : warnings)
        std::fprintf(stderr, "warning: %s\n", w.c_str());
    if (takes.empty()) {
        std::printf("no labelled takes in %s\n", takesDir.string().c_str());
        return 0;
    }

    // Takes are independent and the engine is safe to share, so they run in parallel.
    const Engine engine;
    std::vector<TakeResult> results(takes.size());
    std::atomic<size_t> next{0};
    const auto work = [&] {
        for (size_t t; (t = next++) < takes.size();)
            results[t] = evaluate(takes[t], engine, settings);
    };
    const size_t threadCount = std::clamp<size_t>(std::thread::hardware_concurrency(), 1, takes.size());
    std::vector<std::thread> threads;
    for (size_t t = 1; t < threadCount; ++t)
        threads.emplace_back(work);
    work();
    for (std::thread& t : threads)
        t.join();

    printTable(stdout, results);
    for (const TakeResult& r : results)
        for (const std::string& d : details)
            if (d == "all" || d == r.spec->id || (d == "fail" && (r.suspects || !r.error.empty()))) {
                printDetail(stdout, r);
                break;
            }

    int status = 0;
    if (!midiDir.empty())
        for (const TakeResult& r : results) {
            if (!r.error.empty())
                continue;
            const std::vector<std::uint8_t> midi = toMidiFile(r.pattern);
            if (!writeFile(midiDir / (r.spec->id + ".mid"), midi.data(), midi.size())) {
                std::fprintf(stderr, "beatbox_eval: cannot write MIDI to %s\n", midiDir.string().c_str());
                status = 1;
                break;
            }
        }
    if (!jsonPath.empty()) {
        const std::string json = toJson(results, settings);
        if (!writeFile(jsonPath, json.data(), json.size())) {
            std::fprintf(stderr, "beatbox_eval: cannot write %s\n", jsonPath.string().c_str());
            status = 1;
        }
    }
    return status;
}
