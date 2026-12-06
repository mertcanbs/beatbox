#include "takes.h"

#include "dr_wav.h"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <iterator>

namespace beatbox::eval {

namespace fs = std::filesystem;

namespace {

bool readFile(const fs::path& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return false;
    out.assign(std::istreambuf_iterator<char>(in), {});
    return !in.bad();
}

}

std::vector<TakeSpec> findTakes(const fs::path& dir, std::vector<std::string>& warnings) {
    std::vector<TakeSpec> takes;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        const fs::path& wav = entry.path();
        const std::string stem = wav.stem().string();
        if (wav.extension() != ".wav" || !stem.starts_with("take-"))
            continue;
        fs::path jsonPath = wav;
        jsonPath.replace_extension(".json");
        std::string text;
        if (!readFile(jsonPath, text)) {
            warnings.push_back(stem + ": no labels (" + jsonPath.filename().string() + " missing), skipped");
            continue;
        }
        const auto json = nlohmann::json::parse(text, nullptr, false);
        const auto hits = json.is_object() ? json.find("hits") : json.end();
        if (json.is_discarded() || !json.is_object() || hits == json.end() || !hits->is_array()) {
            warnings.push_back(stem + ": malformed JSON, skipped");
            continue;
        }
        TakeSpec take{stem, wav, {}, {}, {}, {}};
        for (const auto& hit : *hits)
            if (hit.is_string())
                take.tokens.push_back(hit.get<std::string>());
        if (take.tokens.empty()) {
            warnings.push_back(stem + ": unlabelled, skipped");
            continue;
        }
        take.labels.reserve(take.tokens.size());
        for (const std::string& t : take.tokens)
            take.labels.push_back(parseToken(t));
        if (const auto bpm = json.find("bpm"); bpm != json.end() && bpm->is_number() && bpm->get<double>() > 0)
            take.bpm = bpm->get<double>();
        if (const auto said = json.find("said"); said != json.end() && said->is_string())
            take.said = said->get<std::string>();
        takes.push_back(std::move(take));
    }
    std::sort(takes.begin(), takes.end(), [](const TakeSpec& a, const TakeSpec& b) { return a.id < b.id; });
    return takes;
}

bool readWav(const fs::path& path, Take& take, std::string& error) {
    std::string bytes;
    if (!readFile(path, bytes)) {
        error = "cannot read " + path.filename().string();
        return false;
    }
    drwav wav;
    if (!drwav_init_memory(&wav, bytes.data(), bytes.size(), nullptr)) {
        error = "not a WAV file";
        return false;
    }
    const size_t channels = wav.channels;
    const auto frames = static_cast<size_t>(wav.totalPCMFrameCount);
    take.sampleRate = wav.sampleRate;
    take.samples.resize(frames * channels);
    const auto read = static_cast<size_t>(drwav_read_pcm_frames_f32(&wav, frames, take.samples.data()));
    drwav_uninit(&wav);
    if (channels == 0 || read == 0 || take.sampleRate <= 0) {
        error = "empty or unsupported WAV";
        return false;
    }
    if (channels > 1)
        for (size_t f = 0; f < read; ++f) {
            float sum = 0;
            for (size_t c = 0; c < channels; ++c)
                sum += take.samples[f * channels + c];
            take.samples[f] = sum / static_cast<float>(channels);
        }
    take.samples.resize(read);
    return true;
}

bool writeFile(const fs::path& path, const void* data, size_t size) {
    std::ofstream out(path, std::ios::binary);
    out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    return static_cast<bool>(out);
}

}
