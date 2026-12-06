#pragma once

#include <complex>
#include <memory>
#include <span>

struct PFFFT_Setup;

namespace beatbox {

// Real FFT of a fixed size. Owns its scratch buffers, so one instance is not shared between threads; construct one per
// call or per worker. Move-only.
class Fft {
public:
    // size must be valid: a multiple of 32 whose other factors are 2, 3 and 5. Any power of two >= 32 is valid.
    explicit Fft(int fftSize);
    Fft(Fft&&) noexcept;
    Fft& operator=(Fft&&) noexcept;
    ~Fft();

    int size() const noexcept { return n; }
    int bins() const noexcept { return n / 2 + 1; }

    static bool isValidSize(int fftSize) noexcept;
    static int nextValidSize(int minimum) noexcept; // smallest valid size >= minimum

    // in: size() samples. out: bins() values, unscaled.
    void forward(std::span<const float> in, std::span<std::complex<float>> out);
    // in: bins() values; imaginary parts of DC and Nyquist are ignored. out: size() samples. inverse(forward(x)) == x.
    void inverse(std::span<const std::complex<float>> in, std::span<float> out);
    // in: size() samples. out: bins() magnitudes |X[k]|, unscaled.
    void magnitudes(std::span<const float> in, std::span<float> out);

private:
    struct AlignedFree {
        void operator()(float* p) const noexcept;
    };
    struct SetupFree {
        void operator()(PFFFT_Setup* p) const noexcept;
    };

    const float* transform(std::span<const float> in); // ordered forward spectrum in spec

    int n = 0;
    std::unique_ptr<PFFFT_Setup, SetupFree> setup;
    std::unique_ptr<float, AlignedFree> buffer; // n: aligned time-domain copy
    std::unique_ptr<float, AlignedFree> spec;   // n: ordered spectrum, pffft layout
    std::unique_ptr<float, AlignedFree> work;   // n: pffft scratch
};

}
