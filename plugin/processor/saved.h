#pragma once

#include <beatbox/types.h>

#include <juce_core/juce_core.h>

#include <memory>
#include <optional>
#include <vector>

namespace beatbox {

// A take as a host project keeps it: mono FLAC, 24-bit, normalised to the take's peak.
struct StoredTake {
    juce::MemoryBlock flac;
    double sampleRate = 0; // exact; the FLAC header holds it rounded
    float scale = 1;       // the take's peak: decoded samples are multiplied by it
    std::optional<HostTiming> host;
};

// What a host project keeps of a Session. The analysis is not kept: the engine runs again on restore.
struct SavedSession {
    std::shared_ptr<const StoredTake> take; // null: Empty
    int tempoShift = 0;
    std::vector<std::optional<Drum>> overrides; // the user's reassignments
    std::vector<Drum> drums;                    // every voice's drum when saved, pinned on restore; empty from v1
    bool looping = false;
};

std::shared_ptr<const StoredTake> encodeTake(const Take& take, std::optional<HostTiming> host); // null on failure
std::optional<Take> decodeTake(const StoredTake& stored);                                       // empty if corrupt

void writeSaved(const SavedSession& saved, juce::OutputStream& out);
std::optional<SavedSession> readSaved(juce::InputStream& in); // empty if corrupt or truncated

}
