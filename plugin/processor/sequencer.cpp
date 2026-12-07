#include "processor/sequencer.h"

#include <beatbox/midi.h>

#include <algorithm>
#include <cmath>

namespace beatbox {

namespace {

constexpr double kJumpSeconds = 0.001;        // host positions further than this from where we are count as a jump
constexpr std::uint8_t kReleaseVelocity = 64; // as in toMidiFile

double wrap(double beat, double length) noexcept {
    double r = std::fmod(beat, length);
    if (r < 0)
        r += length;
    return r < length ? r : 0;
}

}

Sequencer::Sequencer() {
    for (int d = 0; d < kDrumCount; ++d)
        keys[static_cast<size_t>(d)] = static_cast<std::uint8_t>(gmNote(static_cast<Drum>(d)));
}

void Sequencer::process(const Pattern* pattern, double hostAnchor, const Transport& transport, int samples,
                        juce::MidiBuffer& midi, DrumSink* sink) noexcept {
    if (samples <= 0)
        return;
    const bool host = transport.playing && transport.bpm > 0;
    const double bpm = host ? transport.bpm : pattern != nullptr ? pattern->bpm : 0;
    if (pattern == nullptr || pattern->bars <= 0 || rate <= 0 || !(bpm > 0)) {
        endAll(midi, 0);
        mode = Mode::Idle;
        return;
    }

    const double len = pattern->bars * 4.0;
    const double perSample = bpm / (60 * rate); // beats
    // The block plays the notes in [beat, stop), timed from half a sample before its first sample so that each lands
    // on its nearest sample. `beat` is where the last block stopped, `lead` before the first sample: carrying it over
    // exactly means no note is lost or doubled at a block boundary.
    const double half = perSample / 2;
    double correction = 0; // host drift absorbed by this block
    if (host) {
        const double target = wrap(transport.ppq - hostAnchor, len);
        double drift = target - (beat + lead);
        if (drift > len / 2)
            drift -= len;
        else if (drift < -len / 2)
            drift += len;
        if (mode != Mode::Host || !juce::exactlyEqual(hostAnchor, anchor) || !juce::exactlyEqual(len, length)
            || std::abs(drift) > kJumpSeconds * bpm / 60) {
            beat = wrap(target - half, len);
            lead = half;
        } else if (std::abs(drift) >= half) {
            correction = drift; // at the block's end, so the host's clock never runs away from ours
        }
        mode = Mode::Host;
        anchor = hostAnchor;
    } else {
        if (mode != Mode::Free) {
            beat = wrap(-half, len);
            lead = half;
        } else if (beat >= len) {
            beat = std::fmod(beat, len);
        }
        mode = Mode::Free;
    }
    length = len;

    const double advance = perSample * samples + correction; // of the first sample, to the next block's
    double stop = beat + std::max(0.0, lead - half + advance);
    const double next = lead + advance - (stop - beat);

    for (auto& s : sounding)
        s.startedAt = -1;
    const auto sampleOf = [&](double rel) { return std::clamp(static_cast<int>(rel / perSample), 0, samples - 1); };
    const auto& notes = pattern->notes;
    const auto byBeat = [](const Note& n, double b) { return n.beat < b; };

    double from = beat;
    double base = half - lead; // beats from half a sample before the first sample to `from`
    for (;;) {
        const double to = std::min(stop, len);
        for (auto it = std::lower_bound(notes.begin(), notes.end(), from, byBeat); it != notes.end() && it->beat < to;
             ++it) {
            const double rel = base + (it->beat - from);
            const int at = sampleOf(rel);
            auto& s = sounding[static_cast<size_t>(it->drum)];
            const auto key = keys[static_cast<size_t>(it->drum)];
            if (s.startedAt == at)
                continue; // the same drum twice on one sample
            if (s.on)
                midi.addEvent(juce::MidiMessage::noteOff(kChannel, key, kReleaseVelocity),
                              sampleOf(std::min(s.off, rel)));
            const auto velocity = std::clamp<std::uint8_t>(it->velocity, 1, 127);
            midi.addEvent(juce::MidiMessage::noteOn(kChannel, key, velocity), at);
            if (sink != nullptr)
                sink->hit(it->drum, velocity, at);
            s = {true, rel + std::max(it->length, perSample), at};
        }
        if (stop < len)
            break;
        base += len - from;
        stop -= len;
        from = 0;
    }
    beat = stop;
    lead = next;

    for (size_t d = 0; d < sounding.size(); ++d) {
        auto& s = sounding[d];
        if (!s.on)
            continue;
        if (const int at = sampleOf(s.off); s.off < advance && at > s.startedAt) {
            midi.addEvent(juce::MidiMessage::noteOff(kChannel, keys[d], kReleaseVelocity), at);
            s.on = false;
        } else {
            s.off = std::max(0.0, s.off - advance);
        }
    }
}

double Sequencer::position() const noexcept { return mode == Mode::Idle ? -1 : wrap(beat + lead, length); }

void Sequencer::endAll(juce::MidiBuffer& midi, int sampleOffset) noexcept {
    for (size_t d = 0; d < sounding.size(); ++d) {
        if (sounding[d].on)
            midi.addEvent(juce::MidiMessage::noteOff(kChannel, keys[d], kReleaseVelocity), sampleOffset);
        sounding[d].on = false;
    }
}

}
