#include "dsp/spectrum.h"

#include "dsp/fft.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace beatbox {

std::vector<float> hann(int n) {
    std::vector<float> w(static_cast<size_t>(n));
    const double step = 2.0 * std::numbers::pi / n;
    for (int i = 0; i < n; ++i)
        w[static_cast<size_t>(i)] = static_cast<float>(0.5 - 0.5 * std::cos(step * i));
    return w;
}

Spectrogram stft(std::span<const float> audio, int fftSize, int hop) {
    Spectrogram s;
    s.fftSize = fftSize;
    s.hop = hop;
    s.bins = fftSize / 2 + 1;
    s.frames = static_cast<int>(audio.size()) / hop + 1;
    s.mag.resize(static_cast<size_t>(s.frames) * static_cast<size_t>(s.bins));

    Fft fft(fftSize);
    const std::vector<float> window = hann(fftSize);
    std::vector<float> frame(static_cast<size_t>(fftSize));
    const auto size = static_cast<std::ptrdiff_t>(audio.size());
    for (int f = 0; f < s.frames; ++f) {
        const std::ptrdiff_t start = static_cast<std::ptrdiff_t>(f) * hop - fftSize / 2;
        const std::ptrdiff_t from = std::max<std::ptrdiff_t>(0, -start);
        const std::ptrdiff_t to = std::min<std::ptrdiff_t>(fftSize, size - start);
        std::fill(frame.begin(), frame.end(), 0.0f);
        for (std::ptrdiff_t i = from; i < to; ++i)
            frame[static_cast<size_t>(i)] = audio[static_cast<size_t>(start + i)] * window[static_cast<size_t>(i)];
        fft.magnitudes(
            frame, {s.mag.data() + static_cast<size_t>(f) * static_cast<size_t>(s.bins), static_cast<size_t>(s.bins)});
    }
    return s;
}

}
