#pragma once

#include <algorithm>
#include <cmath>

namespace beatbox {

inline constexpr float kSilenceDb = -200.0f; // floor for log of zero

inline float ampToDb(float amp) noexcept { return 20.0f * std::log10(std::max(amp, 1e-10f)); }
inline float powerToDb(float power) noexcept { return 10.0f * std::log10(std::max(power, 1e-20f)); }
inline float dbToAmp(float db) noexcept { return std::pow(10.0f, db / 20.0f); }
inline float dbToPower(float db) noexcept { return std::pow(10.0f, db / 10.0f); }

}
