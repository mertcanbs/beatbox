#pragma once

#include "beatbox/types.h"

#include <span>
#include <vector>

namespace beatbox {

// Band-limited resampling (Kaiser-windowed sinc, about 85 dB stopband; passband to ~0.83 of the lower Nyquist).
// Output length is round(in.size() * toRate / fromRate); output sample n sits at time n / toRate.
std::vector<float> resample(std::span<const float> in, double fromRate, double toRate = kAnalysisRate);

}
