#include "processor/session.h"

#include "worker/decode.h"

#include <beatbox/engine.h>

#include <algorithm>
#include <utility>

namespace beatbox {

namespace {

static_assert(std::atomic<double>::is_always_lock_free);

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

Session::Session(Engine e, const std::atomic<float>& d)
    : engine(std::make_unique<const Engine>(std::move(e))), dial(d), profile(std::make_shared<const Profile>()),
      worker([this] { return work(); }) {
    formats.registerBasicFormats();
}

Session::~Session() = default;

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
        auto& overrides = settings.overrides;
        if (overrides.size() <= static_cast<size_t>(voice))
            overrides.resize(static_cast<size_t>(voice) + 1);
        overrides[static_cast<size_t>(voice)] = drum;
        settingsChanged = true;
    }
    worker.wake();
}

void Session::auditionVoice(int voice) {
    if (voice >= 0)
        auditionRequest.store(voice, std::memory_order_relaxed);
}

std::shared_ptr<const Snapshot> Session::snapshot() const {
    const std::lock_guard lock(mutex);
    return latest;
}

void Session::prepare(double sampleRate) {
    capture.prepare(sampleRate);
    audition.prepare(sampleRate);
    sequencer.prepare(sampleRate);
    worker.wake(); // a take cut short by a rate change is waiting
}

void Session::process(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi, int inputChannels,
                      juce::AudioPlayHead* playHead) noexcept {
    capture.process(buffer.getArrayOfReadPointers(), std::min(inputChannels, buffer.getNumChannels()),
                    buffer.getNumSamples(), playHead);

    const Snapshot* snap = toAudio.acquire();
    // A retired snapshot may be freed by the worker at any moment: stop reading its take at once.
    if (audition.playing() != nullptr && (snap == nullptr || snap->take.get() != audition.playing()))
        audition.stop();
    if (const int voice = auditionRequest.exchange(-1, std::memory_order_relaxed); voice >= 0 && snap != nullptr)
        audition.start(*snap, voice);
    audition.render(buffer);

    const Pattern* pattern = nullptr;
    double anchor = 0;
    if (snap != nullptr) {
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
    sequencer.process(pattern, anchor, transportOf(playHead), buffer.getNumSamples(), midi, nullptr);
    playheadBeat.store(sequencer.position(), std::memory_order_relaxed);
}

bool Session::work() {
    if (auto recorded = capture.collect()) {
        if (recorded->take.samples.empty())
            setState(restingState());
        else
            analyse(std::move(recorded->take), recorded->host);
    }

    std::optional<juce::File> file;
    {
        const std::lock_guard lock(mutex);
        file = std::exchange(pendingFile, std::nullopt);
    }
    if (file) {
        if (auto take = decodeAudioFile(formats, *file, Capture::kMaxSeconds); take && !take->samples.empty())
            analyse(std::move(*take), std::nullopt);
        else
            setState(restingState());
    }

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

void Session::analyse(Take take, std::optional<HostTiming> host) {
    setState(State::Analysing);
    {
        const std::lock_guard lock(mutex);
        settings = {};
        settingsChanged = false;
    }
    auto shared = std::make_shared<const Take>(std::move(take));
    auto analysis = std::make_shared<const Analysis>(engine->analyze(*shared, host));
    arrange(std::move(shared), std::move(analysis), host);
    looping.store(true, std::memory_order_relaxed);
    setState(State::Ready);
}

void Session::arrange(std::shared_ptr<const Take> take, std::shared_ptr<const Analysis> analysis,
                      std::optional<HostTiming> host) {
    ArrangeSettings s;
    std::shared_ptr<const Profile> p;
    {
        const std::lock_guard lock(mutex);
        s = settings;
        settingsChanged = false;
        p = profile;
    }
    s.dial = arrangedDial = dial.load(std::memory_order_relaxed);
    Pattern pattern = engine->arrange(*analysis, s, *p);
    auto next = std::make_shared<const Snapshot>(
        Snapshot{std::move(take), std::move(analysis), host, std::move(s), std::move(pattern), ++revision});
    toAudio.publish(next);
    {
        const std::lock_guard lock(mutex);
        latest = std::move(next);
    }
    sendChangeMessage();
}

void Session::setState(State next) {
    current.store(next, std::memory_order_release);
    sendChangeMessage();
}

}
