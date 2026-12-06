#include "dsp/fft.h"

#include <pffft/pffft.h>

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <new>
#include <stdexcept>

namespace beatbox {

namespace {

float* alignedFloats(int count) {
    auto* p = static_cast<float*>(pffft_aligned_malloc(static_cast<size_t>(count) * sizeof(float)));
    if (!p)
        throw std::bad_alloc();
    return p;
}

}

void Fft::AlignedFree::operator()(float* p) const noexcept { pffft_aligned_free(p); }
void Fft::SetupFree::operator()(PFFFT_Setup* p) const noexcept { pffft_destroy_setup(p); }

Fft::Fft(int fftSize) : n(fftSize) {
    if (!isValidSize(fftSize))
        throw std::invalid_argument("Fft: invalid size");
    setup.reset(pffft_new_setup(fftSize, PFFFT_REAL));
    if (!setup)
        throw std::invalid_argument("Fft: invalid size");
    buffer.reset(alignedFloats(fftSize));
    spec.reset(alignedFloats(fftSize));
    work.reset(alignedFloats(fftSize));
}

Fft::Fft(Fft&&) noexcept = default;
Fft& Fft::operator=(Fft&&) noexcept = default;
Fft::~Fft() = default;

bool Fft::isValidSize(int fftSize) noexcept { return fftSize >= 32 && pffft_is_valid_size(fftSize, PFFFT_REAL) != 0; }

int Fft::nextValidSize(int minimum) noexcept {
    return minimum <= 32 ? 32 : pffft_nearest_transform_size(minimum, PFFFT_REAL, 1);
}

const float* Fft::transform(std::span<const float> in) {
    assert(static_cast<int>(in.size()) >= n);
    const float* src = in.data();
    // pffft needs 16-byte aligned input; copy only when the caller's buffer is not.
    if (reinterpret_cast<std::uintptr_t>(src) % 16 != 0) {
        std::memcpy(buffer.get(), src, static_cast<size_t>(n) * sizeof(float));
        src = buffer.get();
    }
    pffft_transform_ordered(setup.get(), src, spec.get(), work.get(), PFFFT_FORWARD);
    return spec.get();
}

// Ordered real layout: s[0] = DC, s[1] = Nyquist, then (re, im) pairs for bins 1 .. n/2 - 1.
void Fft::forward(std::span<const float> in, std::span<std::complex<float>> out) {
    assert(static_cast<int>(out.size()) >= bins());
    const float* s = transform(in);
    std::complex<float>* o = out.data();
    const int half = n / 2;
    o[0] = {s[0], 0.0f};
    o[half] = {s[1], 0.0f};
    for (int k = 1; k < half; ++k)
        o[k] = {s[2 * k], s[2 * k + 1]};
}

void Fft::inverse(std::span<const std::complex<float>> in, std::span<float> out) {
    assert(static_cast<int>(in.size()) >= bins() && static_cast<int>(out.size()) >= n);
    const std::complex<float>* x = in.data();
    float* s = spec.get();
    const int half = n / 2;
    s[0] = x[0].real();
    s[1] = x[half].real();
    for (int k = 1; k < half; ++k) {
        s[2 * k] = x[k].real();
        s[2 * k + 1] = x[k].imag();
    }
    pffft_transform_ordered(setup.get(), s, buffer.get(), work.get(), PFFFT_BACKWARD);
    const float scale = 1.0f / static_cast<float>(n);
    const float* b = buffer.get();
    float* o = out.data();
    for (int i = 0; i < n; ++i)
        o[i] = b[i] * scale;
}

void Fft::magnitudes(std::span<const float> in, std::span<float> out) {
    assert(static_cast<int>(out.size()) >= bins());
    const float* s = transform(in);
    float* o = out.data();
    const int half = n / 2;
    o[0] = std::abs(s[0]);
    o[half] = std::abs(s[1]);
    for (int k = 1; k < half; ++k)
        o[k] = std::sqrt(s[2 * k] * s[2 * k] + s[2 * k + 1] * s[2 * k + 1]);
}

}
