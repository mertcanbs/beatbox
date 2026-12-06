#pragma once

#include "beatbox/stages.h"

#include <memory>

namespace beatbox {

struct DescriberConfig {
    // The consonant; the body (vowel or noise) follows. A sound shorter than twice this is all body.
    double attackSeconds = 0.02;
    int fftSize = 2048; // a valid Fft size
    int hop = 512;
    float bandLowHz = 80;     // centre of the first band; brightness 0
    float bandHighHz = 12000; // centre of the last band; brightness 1
    float brightFloorDb = 40; // bands this far under the strongest do not count in brightness
    float lowSplitHz = 200;
    float lowSplitOctaves = 0.6f; // width of the soft split
    float floorHz = 30;           // energy below is ignored (rumble, DC)
    float minPitchHz = 60;
    float maxPitchHz = 800;
    double pitchWindowSeconds = 0.025; // YIN integration window
    double pitchHopSeconds = 0.01;
    float yinThreshold = 0.15f;       // first dip of the normalised difference below this is the period
    float unvoicedPeriodicity = 0.5f; // frame periodicity at or below: unvoiced
    float voicedPeriodicity = 0.8f;   // at or above: voiced
    float pitchMinVoicing = 0.1f;     // below: pitch 0
    float envelopeMinVoicing = 0.5f;  // at or above: bands follow the harmonic envelope
    double envelopeSeconds = 0.005;   // RMS window of the envelope for attack and decay
    float decayDb = 20;
    float startDb = 30; // the sound starts where the envelope first comes within this of its peak
    int minTrillPulses = 3;
};

std::unique_ptr<Describer> makeDescriber(const DescriberConfig& config);

// distance() is the square root of the summed squares of weight * difference. Bands are compared as levels relative to
// the loudest band, -bandFloorDb..0 mapped to 0..1. Scale: two renditions of one sound fall below about 0.2, clearly
// different sounds above about 1. Weights fitted on synthetic sounds and synthesised speech.
struct DistanceConfig {
    float bandFloorDb = 30;
    int formantFirst = 3; // bands 3..11, about 220 Hz..3 kHz: where vowels differ
    int formantLast = 11;
    float formantBands = 1.25f; // on the Euclidean distance of their levels
    float outerBands = 0.3f;
    float brightness = 3;
    float attackBrightness = 1.5f;
    float noisiness = 0.5f;
    float voicing = 0.5f;
    float lowEnergy = 0.5f;
    float pitch = 0.2f;    // per octave, scaled by the lower voicing of the two
    float duration = 0.1f; // per octave
};

float distance(const Descriptor& a, const Descriptor& b, const DistanceConfig& config);

}
