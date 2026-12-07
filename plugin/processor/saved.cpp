#include "processor/saved.h"

#include "processor/capture.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace beatbox {

namespace {

constexpr int kBits = 24;
constexpr int kChunk = 4096;
constexpr double kMaxRate = 768000;
constexpr int kMaxOverrides = 256;
constexpr std::uint8_t kNoDrum = 0xFF;

enum Flags : std::uint8_t { kLooping = 1, kHasTake = 2, kHasHost = 4 };

bool finite(double v) noexcept { return std::isfinite(v); }

}

std::shared_ptr<const StoredTake> encodeTake(const Take& take, std::optional<HostTiming> host) {
    const auto n = take.samples.size();
    if (!(take.sampleRate > 0 && take.sampleRate <= kMaxRate)
        || n > static_cast<size_t>(std::numeric_limits<int>::max()))
        return nullptr;
    float peak = 0;
    for (const float s : take.samples)
        peak = std::max(peak, std::abs(s));
    if (!std::isfinite(peak))
        return nullptr;

    auto stored = std::make_shared<StoredTake>();
    stored->sampleRate = take.sampleRate;
    stored->scale = peak > 0 ? peak : 1;
    stored->host = host;
    {
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream>(stored->flac, false);
        auto writer = juce::FlacAudioFormat().createWriterFor(
            stream, juce::AudioFormatWriterOptions{}
                        .withSampleRate(std::clamp(std::round(take.sampleRate), 1.0, 655350.0))
                        .withNumChannels(1)
                        .withBitsPerSample(kBits));
        if (writer == nullptr)
            return nullptr;
        std::array<float, kChunk> chunk;
        const float gain = 1 / stored->scale;
        for (size_t at = 0; at < n; at += kChunk) {
            const auto count = std::min<size_t>(kChunk, n - at);
            std::transform(take.samples.begin() + static_cast<std::ptrdiff_t>(at),
                           take.samples.begin() + static_cast<std::ptrdiff_t>(at + count), chunk.begin(),
                           [gain](float s) { return s * gain; });
            const float* channels[] = {chunk.data()};
            if (!writer->writeFromFloatArrays(channels, 1, static_cast<int>(count)))
                return nullptr;
        }
    } // the writer finishes the stream when destroyed
    return stored;
}

std::optional<Take> decodeTake(const StoredTake& stored) {
    if (!(stored.sampleRate > 0 && stored.sampleRate <= kMaxRate) || !std::isfinite(stored.scale)
        || !(stored.scale > 0))
        return std::nullopt;
    const std::unique_ptr<juce::AudioFormatReader> reader(
        juce::FlacAudioFormat().createReaderFor(new juce::MemoryInputStream(stored.flac, false), true));
    const auto limit = static_cast<juce::int64>(std::ceil(Capture::kMaxSeconds * stored.sampleRate)) + 1;
    if (reader == nullptr || reader->numChannels != 1 || reader->lengthInSamples < 0 || reader->lengthInSamples > limit)
        return std::nullopt;
    Take take{std::vector<float>(static_cast<size_t>(reader->lengthInSamples)), stored.sampleRate};
    float* channels[] = {take.samples.data()};
    if (!reader->read(channels, 1, 0, static_cast<int>(take.samples.size())))
        return std::nullopt;
    for (float& s : take.samples)
        s *= stored.scale;
    return take;
}

void writeSaved(const SavedSession& saved, juce::OutputStream& out) {
    const StoredTake* take = saved.take.get();
    out.writeByte(static_cast<char>((saved.looping ? kLooping : 0) | (take != nullptr ? kHasTake : 0)
                                    | (take != nullptr && take->host ? kHasHost : 0)));
    out.writeInt(saved.tempoShift);
    const int count = std::min(static_cast<int>(saved.overrides.size()), kMaxOverrides);
    out.writeInt(count);
    for (int v = 0; v < count; ++v) {
        const auto& drum = saved.overrides[static_cast<size_t>(v)];
        out.writeByte(static_cast<char>(drum ? static_cast<std::uint8_t>(*drum) : kNoDrum));
    }
    if (take == nullptr)
        return;
    out.writeDouble(take->sampleRate);
    out.writeFloat(take->scale);
    if (take->host) {
        out.writeDouble(take->host->bpm);
        out.writeDouble(take->host->beatAtStart);
    }
    out.writeInt64(static_cast<juce::int64>(take->flac.getSize()));
    out.write(take->flac.getData(), take->flac.getSize());
    // Appended, so earlier builds read this state too and ignore the pins.
    const int pins = std::min(static_cast<int>(saved.drums.size()), kMaxOverrides);
    out.writeInt(pins);
    for (int v = 0; v < pins; ++v)
        out.writeByte(static_cast<char>(saved.drums[static_cast<size_t>(v)]));
}

std::optional<SavedSession> readSaved(juce::InputStream& in) {
    const auto has = [&in](juce::int64 bytes) { return in.getNumBytesRemaining() >= bytes; };
    if (!has(9))
        return std::nullopt;
    const auto flags = static_cast<std::uint8_t>(in.readByte());
    SavedSession saved;
    saved.looping = (flags & kLooping) != 0;
    saved.tempoShift = std::clamp(in.readInt(), -1, 1);
    const int count = in.readInt();
    if (count < 0 || count > kMaxOverrides || !has(count))
        return std::nullopt;
    saved.overrides.resize(static_cast<size_t>(count));
    for (auto& drum : saved.overrides) {
        const auto d = static_cast<std::uint8_t>(in.readByte());
        if (d < kDrumCount)
            drum = static_cast<Drum>(d);
        else if (d != kNoDrum)
            return std::nullopt;
    }
    if ((flags & kHasTake) == 0)
        return saved;

    auto take = std::make_shared<StoredTake>();
    if (!has(12))
        return std::nullopt;
    take->sampleRate = in.readDouble();
    take->scale = in.readFloat();
    if ((flags & kHasHost) != 0) {
        if (!has(16))
            return std::nullopt;
        HostTiming host{in.readDouble(), in.readDouble()};
        if (!finite(host.bpm) || !(host.bpm > 0) || !finite(host.beatAtStart))
            return std::nullopt;
        take->host = host;
    }
    if (!has(8))
        return std::nullopt;
    const auto size = in.readInt64();
    if (size <= 0 || size > std::numeric_limits<int>::max() || !has(size))
        return std::nullopt;
    take->flac.setSize(static_cast<size_t>(size));
    if (in.read(take->flac.getData(), static_cast<int>(size)) != static_cast<int>(size))
        return std::nullopt;
    saved.take = std::move(take);
    if (in.isExhausted()) // saved before pins
        return saved;
    if (!has(4))
        return std::nullopt;
    const int pins = in.readInt();
    if (pins < 0 || pins > kMaxOverrides || !has(pins))
        return std::nullopt;
    saved.drums.resize(static_cast<size_t>(pins));
    for (auto& drum : saved.drums) {
        const auto d = static_cast<std::uint8_t>(in.readByte());
        if (d >= kDrumCount)
            return std::nullopt;
        drum = static_cast<Drum>(d);
    }
    return saved;
}

}
