#include "processor/profile_store.h"

#include <optional>
#include <string_view>

namespace beatbox {

namespace {

constexpr int kLockTimeout = 2000; // ms; a change takes a few

std::optional<juce::File>& defaultOverride() {
    static std::optional<juce::File> file;
    return file;
}

}

ProfileStore::ProfileStore(juce::File file) : path(std::move(file)) {}

juce::File ProfileStore::defaultFile() {
    if (const auto& file = defaultOverride())
        return *file;
    auto folder = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory);
#if JUCE_MAC
    folder = folder.getChildFile("Application Support"); // userApplicationDataDirectory is ~/Library there
#endif
    return folder.getChildFile("Beatbox").getChildFile("profile.json");
}

void ProfileStore::overrideDefaultFile(juce::File file) { defaultOverride() = std::move(file); }

std::shared_ptr<const Profile> ProfileStore::load() {
    const bool exists = path.existsAsFile();
    const auto time = exists ? path.getLastModificationTime() : juce::Time();
    const auto size = exists ? path.getSize() : 0;
    const std::lock_guard lock(mutex);
    if (cached == nullptr || time != cachedTime || size != cachedSize) {
        // Writers rename a whole file into place, so a read without the lock still sees one whole profile.
        cached = std::make_shared<const Profile>(exists ? read() : Profile());
        cachedTime = time;
        cachedSize = size;
    }
    return cached;
}

bool ProfileStore::change(const std::function<void(Profile&)>& edit) {
    return locked([&] {
        Profile profile = read();
        edit(profile);
        const auto json = profile.toJson();
        if (!path.getParentDirectory().createDirectory())
            return false;
        const juce::TemporaryFile temp(path, juce::TemporaryFile::useHiddenFile);
        {
            juce::FileOutputStream out(temp.getFile());
            if (out.failedToOpen() || !out.write(json.data(), json.size()))
                return false;
            out.flush();
            if (out.getStatus().failed())
                return false;
        }
        if (!temp.overwriteTargetFileWithTemporary())
            return false;
        remember(std::make_shared<const Profile>(std::move(profile)));
        return true;
    });
}

bool ProfileStore::forget() {
    return locked([this] {
        if (!path.deleteFile())
            return false;
        remember(std::make_shared<const Profile>());
        return true;
    });
}

bool ProfileStore::locked(const std::function<bool()>& action) {
    if (path == juce::File())
        return false;
    // On POSIX an InterProcessLock excludes other processes only, so stores in this process take turns here first.
    static std::mutex inProcess;
    const std::lock_guard lock(inProcess);
    juce::InterProcessLock acrossProcesses("Beatbox profile");
    if (!acrossProcesses.enter(kLockTimeout))
        return false;
    const bool done = action();
    acrossProcesses.exit();
    return done;
}

Profile ProfileStore::read() const {
    juce::MemoryBlock data;
    if (!path.existsAsFile() || path.getSize() > kMaxBytes || !path.loadFileAsData(data))
        return {};
    return Profile::fromJson(std::string_view(static_cast<const char*>(data.getData()), data.getSize()));
}

void ProfileStore::remember(std::shared_ptr<const Profile> profile) {
    const bool exists = path.existsAsFile();
    const std::lock_guard lock(mutex);
    cached = std::move(profile);
    cachedTime = exists ? path.getLastModificationTime() : juce::Time();
    cachedSize = exists ? path.getSize() : 0;
}

}
