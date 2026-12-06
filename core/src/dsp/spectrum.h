#pragma once

#include <span>
#include <vector>

namespace beatbox {

// Periodic Hann window of n samples, as used for STFT analysis.
std::vector<float> hann(int n);

// Magnitude STFT. Frame i is centred on sample i * hop (zero-padded beyond the audio), so its time is i * hop / rate.
struct Spectrogram {
    int fftSize = 0;
    int hop = 0;
    int frames = 0;
    int bins = 0;           // fftSize / 2 + 1; bin k is k * rate / fftSize Hz
    std::vector<float> mag; // frames * bins, row-major, unscaled |X|

    std::span<const float> frame(int i) const {
        return {mag.data() + static_cast<size_t>(i) * static_cast<size_t>(bins), static_cast<size_t>(bins)};
    }
};

// Hann-windowed. fftSize must be a valid Fft size. frames = audio.size() / hop + 1.
Spectrogram stft(std::span<const float> audio, int fftSize, int hop);

}
