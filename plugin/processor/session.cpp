#include "processor/session.h"

#include "worker/decode.h"

#include <beatbox/engine.h>
#include <beatbox/midi.h>

#include <algorithm>
#include <utility>

namespace beatbox {

namespace {

static_assert(std::atomic<double>::is_always_lock_free);

constexpr double kPreviewTail = 0.12; // s: the kit's 10 ms level ramp is under -100 dB by then
constexpr int kExportLifetime = 3600; // s
constexpr float kTeach = 1;           // profile weight of a reassignment
constexpr float kApprove = 0.25f;     // of a lane exported untouched

Transport transportOf(juce::AudioPlayHead* playHead) noexcept {
    if (playHead != nullptr)
        if (const auto position = playHead->getPosition(); position && position->getIsPlaying()) {
            const auto bpm = position->getBpm();
            const auto ppq = position->getPpqPosition();
            if (bpm && ppq && *bpm > 0)
                return {true, *bpm, *ppq};
        }
    return {};
}

// Host quarter-note position of the pattern's first beat: the take's first bar line, when the take was recorded to the
// host's bars; otherwise bar 1.
double anchorOf(const Snapshot& snap) noexcept {
    const auto& host = snap.host;
    return host && snap.analysis->grid.fromHost ? host->beatAtStart + snap.analysis->grid.origin * host->bpm / 60 : 0;
}

}

Session::Session(Engine e, juce::File profileFile, const std::atomic<float>& d, const std::atomic<float>& on,
                 const std::atomic<float>& level)
    : engine(std::make_unique<const Engine>(std::move(e))), dial(d), previewOn(on), previewLevel(level),
      store(std::move(profileFile)), profile(std::make_shared<const Profile>()), worker([this] { return work(); }) {
    formats.registerBasicFormats();
}

Session::~Session() {
    worker.stop();
    teach();
}

void Session::startRecording() {
    State s = current.load(std::memory_order_acquire);
    if (!capture.prepared() || (s != State::Empty && s != State::Ready)
        || !current.compare_exchange_strong(s, State::Recording))
        return;
    capture.start();
    worker.wake();
    sendChangeMessage();
}

void Session::stopRecording() {
    if (state() == State::Recording)
        capture.stop();
}

void Session::importFile(const juce::File& file) {
    State s = current.load(std::memory_order_acquire);
    if ((s != State::Empty && s != State::Ready) || !current.compare_exchange_strong(s, State::Analysing))
        return;
    {
        const std::lock_guard lock(mutex);
        pendingFile = file;
    }
    worker.wake();
    sendChangeMessage();
}

void Session::setTempoShift(int shift) {
    shift = std::clamp(shift, -1, 1);
    {
        const std::lock_guard lock(mutex);
        if (settings.tempoShift == shift)
            return;
        settings.tempoShift = shift;
        settingsChanged = true;
    }
    worker.wake();
}

void Session::setVoiceDrum(int voice, Drum drum) {
    {
        const std::lock_guard lock(mutex);
        if (state() != State::Ready || !latest || voice < 0
            || static_cast<size_t>(voice) >= latest->analysis->voices.size())
            return;
        const auto v = static_cast<size_t>(voice);
        if (v < corrections.size() && corrections[v] == drum)
            return;
        for (auto* overrides : {&settings.overrides, &corrections}) {
            if (overrides->size() <= v)
                overrides->resize(v + 1);
            (*overrides)[v] = drum;
        }
        settingsChanged = lessonsChanged = true;
    }
    worker.wake();
}

void Session::forgetProfile() {
    {
        const std::lock_guard lock(mutex);
        forgetRequested = lessonsChanged = true;
    }
    worker.wake();
}

void Session::auditionVoice(int voice) {
    if (voice >= 0)
        auditionRequest.store(voice, std::memory_order_relaxed);
}

juce::File Session::exportMidiFile() {
    const auto snap = snapshot();
    if (snap == nullptr)
        return {};
    const auto root = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("Beatbox MIDI");
    const auto expired = juce::Time::getCurrentTime() - juce::RelativeTime::seconds(kExportLifetime);
    for (const auto& entry : juce::RangedDirectoryIterator(root, false, "*", juce::File::findDirectories)) {
        const auto files = entry.getFile().findChildFiles(juce::File::findFiles, false);
        const auto age = files.isEmpty() ? entry.getModificationTime() : files.getFirst().getLastModificationTime();
        if (age < expired)
            entry.getFile().deleteRecursively();
    }

    // A folder per export keeps the plain file name while earlier exports, from here or another instance, live on.
    const auto folder = root.getChildFile(juce::Uuid().toString());
    const auto file = folder.getChildFile("Beatbox " + juce::String(juce::roundToInt(snap->pattern.bpm)) + "bpm.mid");
    const auto bytes = toMidiFile(snap->pattern);
    if (!folder.createDirectory() || !file.replaceWithData(bytes.data(), bytes.size()))
        return {};
    {
        const std::lock_guard lock(mutex);
        approved = snap->pattern.voiceDrums;
        approvedFor = snap->analysis;
        lessonsChanged = true;
    }
    worker.wake();
    return file;
}

std::shared_ptr<const Snapshot> Session::snapshot() const {
    const std::lock_guard lock(mutex);
    return latest;
}

SavedSession Session::save() const {
    std::shared_ptr<const Snapshot> snap;
    std::shared_ptr<const StoredTake> take;
    {
        const std::lock_guard lock(mutex);
        if (pendingRestore)
            return *pendingRestore;
        snap = latest;
        if (snap && storedFor.lock() == snap->take)
            take = stored;
    }
    SavedSession saved;
    saved.looping = isLooping();
    if (snap == nullptr)
        return saved;
    saved.tempoShift = snap->settings.tempoShift;
    saved.overrides = snap->corrections;
    saved.drums = snap->pattern.voiceDrums;
    if (take == nullptr) {
        take = encodeTake(*snap->take, snap->host);
        const std::lock_guard lock(mutex);
        stored = take;
        storedFor = snap->take;
    }
    saved.take = std::move(take);
    return saved;
}

void Session::restore(SavedSession saved) {
    auto next = std::make_shared<const SavedSession>(std::move(saved));
    {
        const std::lock_guard lock(mutex);
        pendingRestore = std::move(next);
        pendingFile.reset();
    }
    State s = current.load(std::memory_order_acquire);
    while ((s == State::Empty || s == State::Ready) && !current.compare_exchange_weak(s, State::Analysing)) {
    }
    worker.wake();
    sendChangeMessage();
}

void Session::prepare(double sampleRate) {
    capture.prepare(sampleRate);
    audition.prepare(sampleRate);
    sequencer.prepare(sampleRate);
    preview.kit.prepare(sampleRate);
    preview.tail = 0;
    preview.tailLength = static_cast<int>(kPreviewTail * sampleRate);
    worker.wake(); // a take cut short by a rate change is waiting
}

void Session::process(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi, int inputChannels,
                      juce::AudioPlayHead* playHead) noexcept {
    const int samples = buffer.getNumSamples();
    blocks.fetch_add(1, std::memory_order_relaxed);
    capture.process(buffer.getArrayOfReadPointers(), std::min(inputChannels, buffer.getNumChannels()), samples,
                    playHead);
    if (!monitor)
        buffer.clear();

    const Snapshot* snap = toAudio.acquire();
    // A retired snapshot may be freed by the worker at any moment: stop reading its take at once.
    if (audition.playing() != nullptr && (snap == nullptr || snap->take.get() != audition.playing()))
        audition.stop();
    if (const int voice = auditionRequest.exchange(-1, std::memory_order_relaxed); voice >= 0 && snap != nullptr)
        audition.start(*snap, voice);
    audition.render(buffer);

    const Pattern* pattern = nullptr;
    double anchor = 0;
    if (snap == nullptr) {
        playedAnalysis = nullptr;
    } else {
        // Addresses only: the new analysis was allocated while the old snapshot was still held, so they cannot match.
        if (snap->analysis.get() != playedAnalysis) {
            playedAnalysis = snap->analysis.get();
            sequencer.restart();
        }
        if (looping.load(std::memory_order_relaxed)) {
            pattern = &snap->pattern;
            anchor = anchorOf(*snap);
        }
    }

    // Switched off, the kit takes no new notes and fades out on its level ramp; then it is silenced for good.
    const bool on = previewOn.load(std::memory_order_relaxed) >= 0.5f;
    const float level = previewLevel.load(std::memory_order_relaxed);
    preview.kit.setLevel(on ? level * level : 0.0f);
    if (on && preview.tail <= 0)
        preview.kit.reset(); // silent: start at the level instead of ramping up to it
    sequencer.process(pattern, anchor, transportOf(playHead), samples, midi, on ? &preview : nullptr);
    playheadBeat.store(sequencer.position(), std::memory_order_relaxed);
    if (on)
        preview.tail = preview.tailLength;
    if (preview.tail > 0) {
        preview.kit.render(buffer.getArrayOfWritePointers(), buffer.getNumChannels(), samples);
        if (!on && (preview.tail -= samples) <= 0)
            preview.kit.reset();
    }
}

bool Session::work() {
    teach();
    const auto b = blocks.load(std::memory_order_relaxed);
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (b != seenBlocks || state() != State::Recording || !capture.stopPending()) {
        seenBlocks = b;
        blocksSeenAt = now;
    } else if (now - blocksSeenAt > kStallTimeout * 1000) {
        capture.abandon();
        setState(restingState());
    }

    if (auto recorded = capture.collect()) {
        if (recorded->take.samples.empty()) {
            setState(restingState());
        } else {
            setState(State::Analysing);
            analyse(std::make_shared<const Take>(std::move(recorded->take)), recorded->host);
            setState(State::Ready);
        }
    }

    std::optional<juce::File> file;
    {
        const std::lock_guard lock(mutex);
        file = std::exchange(pendingFile, std::nullopt);
    }
    if (file) {
        if (auto take = decodeAudioFile(formats, *file, Capture::kMaxSeconds); take && !take->samples.empty()) {
            analyse(std::make_shared<const Take>(std::move(*take)), std::nullopt);
            setState(State::Ready);
        } else {
            setState(restingState());
        }
    }

    std::shared_ptr<const SavedSession> saved;
    {
        const std::lock_guard lock(mutex);
        saved = pendingRestore;
    }
    if (saved)
        apply(saved);

    if (latest) {
        bool changed = !juce::exactlyEqual(dial.load(std::memory_order_relaxed), arrangedDial);
        {
            const std::lock_guard lock(mutex);
            changed = changed || settingsChanged;
        }
        if (changed)
            arrange(latest->take, latest->analysis, latest->host);
    }

    const State s = state();
    return s == State::Recording || s == State::Ready;
}

void Session::analyse(std::shared_ptr<const Take> take, std::optional<HostTiming> host, ArrangeSettings fresh,
                      Overrides chosen, bool loop) {
    teach(); // the outgoing take's last word, before this take reads the profile
    profile = store.load();
    // A restored reassignment was learnt when it was made: it is this take's lesson, but not to be taken back.
    taught.assign(chosen.size(), std::nullopt);
    for (size_t v = 0; v < chosen.size(); ++v)
        if (chosen[v])
            taught[v] = Lesson{*chosen[v], kTeach, false};
    {
        const std::lock_guard lock(mutex);
        settings = std::move(fresh);
        corrections = std::move(chosen);
        settingsChanged = false;
        approved.clear();
        approvedFor.reset();
        lessonsChanged = forgetRequested;
    }
    auto analysis = std::make_shared<const Analysis>(engine->analyze(*take, host));
    looping.store(loop, std::memory_order_relaxed);
    arrange(std::move(take), std::move(analysis), host);
}

void Session::apply(const std::shared_ptr<const SavedSession>& saved) {
    // A recording in progress carries on, and its take will replace this one.
    State s = current.load(std::memory_order_acquire);
    while (s != State::Recording && s != State::Analysing && !current.compare_exchange_weak(s, State::Analysing)) {
    }
    const bool recording = s == State::Recording;
    if (!recording)
        sendChangeMessage();

    std::shared_ptr<const Take> take;
    if (saved->take)
        if (auto decoded = decodeTake(*saved->take); decoded && !decoded->samples.empty())
            take = std::make_shared<const Take>(std::move(*decoded));
    if (take) {
        {
            const std::lock_guard lock(mutex);
            stored = saved->take; // saving again writes the same bytes
            storedFor = take;
        }
        // Pinned to the drums they had when saved, whatever the profile has learnt since; corrections take precedence.
        ArrangeSettings fresh{.tempoShift = saved->tempoShift, .overrides = saved->overrides};
        fresh.overrides.resize(std::max(fresh.overrides.size(), saved->drums.size()));
        for (size_t v = 0; v < saved->drums.size(); ++v)
            if (!fresh.overrides[v])
                fresh.overrides[v] = saved->drums[v];
        analyse(take, saved->take->host, std::move(fresh), saved->overrides, saved->looping);
    } else {
        looping.store(false, std::memory_order_relaxed);
        toAudio.publish(nullptr);
        {
            const std::lock_guard lock(mutex);
            latest.reset();
            settings = {};
            corrections.clear();
            settingsChanged = false;
        }
        taught.clear();
        sendChangeMessage();
    }
    {
        const std::lock_guard lock(mutex);
        if (pendingRestore == saved)
            pendingRestore.reset();
    }
    if (!recording)
        setState(restingState());
}

void Session::arrange(std::shared_ptr<const Take> take, std::shared_ptr<const Analysis> analysis,
                      std::optional<HostTiming> host) {
    ArrangeSettings s;
    Overrides c;
    {
        const std::lock_guard lock(mutex);
        s = settings;
        c = corrections;
        settingsChanged = false;
    }
    s.dial = arrangedDial = dial.load(std::memory_order_relaxed);
    Pattern pattern = engine->arrange(*analysis, s, *profile);
    auto next = std::make_shared<const Snapshot>(Snapshot{std::move(take), std::move(analysis), host, std::move(s),
                                                          std::move(c), std::move(pattern), ++revision});
    toAudio.publish(next);
    {
        const std::lock_guard lock(mutex);
        latest = std::move(next);
    }
    sendChangeMessage();
}

void Session::teach() {
    Overrides chosen;
    std::vector<Drum> exported;
    bool forget = false;
    {
        const std::lock_guard lock(mutex);
        if (!std::exchange(lessonsChanged, false))
            return;
        forget = std::exchange(forgetRequested, false);
        if (latest) {
            chosen = corrections;
            if (approvedFor.lock() == latest->analysis)
                exported = approved;
        }
    }

    // Last word wins, once: a voice's lesson is its reassignment, else its exported drum, and replaces what it taught.
    std::vector<std::pair<size_t, Lesson>> changes;
    if (latest) {
        const size_t voices = latest->analysis->voices.size();
        taught.resize(voices);
        for (size_t v = 0; v < voices; ++v) {
            std::optional<Lesson> lesson;
            if (v < chosen.size() && chosen[v])
                lesson = Lesson{*chosen[v], kTeach, true};
            else if (v < exported.size())
                lesson = Lesson{exported[v], kApprove, true};
            if (lesson
                && (!taught[v] || taught[v]->drum != lesson->drum
                    || !juce::exactlyEqual(taught[v]->weight, lesson->weight)))
                changes.emplace_back(v, *lesson);
        }
    }
    if (!changes.empty()) {
        const auto& voices = latest->analysis->voices;
        const bool written = store.change([&](Profile& p) {
            for (const auto& [v, lesson] : changes) {
                if (const auto& old = taught[v]; old && old->written)
                    p.unlearn(voices[v].centroid, old->drum, old->weight);
                p.learn(voices[v].centroid, lesson.drum, lesson.weight);
            }
        });
        // Not retried when the write failed: the worker must not stall on a locked or full disk.
        for (auto& [v, lesson] : changes) {
            lesson.written = written;
            taught[v] = lesson;
        }
    }
    if (forget && store.forget())
        for (auto& lesson : taught)
            if (lesson)
                lesson->written = false;
}

void Session::setState(State next) {
    current.store(next, std::memory_order_release);
    sendChangeMessage();
}

}
