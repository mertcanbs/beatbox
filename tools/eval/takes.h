#pragma once

#include "metrics.h"

#include "beatbox/types.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace beatbox::eval {

// One take from tools/take-recorder: take-NNN.wav with its take-NNN.json labels.
struct TakeSpec {
    std::string id;
    std::filesystem::path wav;
    std::vector<std::string> tokens; // as written
    std::vector<Label> labels;       // parallel to tokens
    std::optional<double> bpm;
    std::string said;
};

// Labelled takes sorted by id. Takes without labels or with unreadable JSON are skipped with a warning.
std::vector<TakeSpec> findTakes(const std::filesystem::path& dir, std::vector<std::string>& warnings);

// Any PCM or float WAV; channels are averaged.
bool readWav(const std::filesystem::path& path, Take& take, std::string& error);

bool writeFile(const std::filesystem::path& path, const void* data, size_t size);

}
