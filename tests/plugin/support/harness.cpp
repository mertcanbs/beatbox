#include "plugin/support/harness.h"

#include "plugin/support/allocations.h"
#include "support/signals.h"

#include <algorithm>
#include <chrono>
#include <thread>

namespace beatbox::test {

PluginHarness::PluginHarness(double sampleRate, Engine engine, juce::File profile)
    : rate(sampleRate), plugin(std::make_unique<Processor>(std::move(engine), std::move(profile))) {
    plugin->setRateAndBufferSizeDetails(rate, kBlock);
    plugin->prepareToPlay(rate, kBlock);
    midi.ensureSize(4096);
}

std::vector<float> PluginHarness::play(std::span<const float> mono) {
    std::vector<float> out;
    out.reserve(mono.size());
    for (size_t at = 0; at < mono.size(); at += kBlock) {
        const int n = static_cast<int>(std::min<size_t>(kBlock, mono.size() - at));
        juce::AudioBuffer<float> block(buffer.getArrayOfWritePointers(), 2, n);
        for (int c = 0; c < 2; ++c)
            std::copy_n(mono.data() + at, n, block.getWritePointer(c));
        {
            const AllocationCounter counter;
            plugin->processBlock(block, midi);
            allocs += counter.count();
        }
        output.addEvents(midi, 0, n, played);
        played += n;
        out.insert(out.end(), block.getReadPointer(0), block.getReadPointer(0) + n);
    }
    return out;
}

std::vector<float> PluginHarness::playSilence(double seconds) {
    return play(std::vector<float>(static_cast<size_t>(seconds * rate)));
}

void PluginHarness::record(std::span<const float> mono) {
    session().startRecording();
    play(mono);
    session().stopRecording();
    playSilence(static_cast<double>(kBlock) / rate);
}

void PluginHarness::setParameter(const juce::ParameterID& id, float value) {
    auto* parameter = plugin->parameters().getParameter(id.getParamID());
    parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
}

bool waitFor(const std::function<bool()>& condition, double timeoutSeconds) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::duration<double>(timeoutSeconds);
    while (!condition()) {
        if (std::chrono::steady_clock::now() > deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return true;
}

std::vector<float> clearTake(double sampleRate) {
    const auto thump = test::thump(0.15, sampleRate);
    const auto burst = test::noiseBurst(4000, 0.08, 1, sampleRate);
    TakeBuilder builder(3.0, sampleRate);
    builder.noiseFloor(-60);
    for (int i = 0; i < 4; ++i)
        builder.add(0.5 + 0.5 * i, i % 2 == 0 ? std::span<const float>(thump) : std::span<const float>(burst));
    return builder.samples();
}

}
