#pragma once

#include <beatbox/profile.h>

#include <juce_core/juce_core.h>

#include <functional>
#include <memory>
#include <mutex>

namespace beatbox {

// The user's profile on disk, shared by every instance in every host and the Standalone. The file is the single source
// of truth: each change is one read-modify-write under a lock held across processes, written to a temporary file and
// renamed over the old one, so a crash mid-write leaves the old file. A missing, unreadable or corrupt file reads as an
// empty profile and is replaced only by the next change. Thread-safe; file I/O, so never on the audio thread.
class ProfileStore {
public:
    static constexpr juce::int64 kMaxBytes = 4 << 20; // a full profile is ~150 kB; anything larger is not ours

    explicit ProfileStore(juce::File file); // juce::File(): a store that is always empty and never writes

    // <user application data>/Beatbox/profile.json, unless overridden. Tests point it elsewhere before creating any
    // Processor, so a test run never touches the user's profile.
    static juce::File defaultFile();
    static void overrideDefaultFile(juce::File file);

    const juce::File& file() const noexcept { return path; }

    // The profile as the file holds it; read again only when the file's modification time or size has changed.
    std::shared_ptr<const Profile> load();
    bool change(const std::function<void(Profile&)>& edit); // false if the lock or the write failed
    bool forget();                                          // deletes the file

private:
    bool locked(const std::function<bool()>& action); // false if disabled or the lock timed out
    Profile read() const;
    void remember(std::shared_ptr<const Profile> profile); // what the file now holds; under the lock

    const juce::File path;
    std::mutex mutex; // guards the cache below
    std::shared_ptr<const Profile> cached;
    juce::Time cachedTime;
    juce::int64 cachedSize = 0;
};

}
