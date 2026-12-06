#pragma once

#include "beatbox/stages.h"

#include <memory>

namespace beatbox {

struct SegmenterConfig {
    // Energy envelopes, one frame per hop, RMS over a trailing window. The long one segments: it spans a low glottal
    // period, so voiced sounds read as smooth. The short one resolves trill pulses.
    double hopSeconds = 0.0015;
    int windowHops = 14;
    int pulseWindowHops = 4;

    // Spectral flux onsets: log-compressed magnitudes, adaptive threshold = local mean + delta.
    int fluxFftSize = 512;
    int fluxHop = 128;
    float fluxCompression = 1000;  // log1p knee, relative to the take's loudest bin
    float fluxDelta = 0.05f;       // fraction of the take's largest flux
    double fluxMeanBefore = 0.03;  // s
    double fluxMeanAfter = 0.01;   // s
    double fluxPeakRadius = 0.008; // s, a peak is the largest flux this close
    double peakSeconds = 0.03;     // s, an onset's energy peak is searched this far after its flux peak

    // Refinement back to the energy rise: walk back from the peak until the envelope is attackDb below it or within
    // riseToleranceDb of the noise, or stops falling: rises riseToleranceDb above the lowest point seen, or sets no
    // new low for riseStallSeconds.
    float attackDb = 40;
    float riseToleranceDb = 3;
    double riseStallSeconds = 0.03;
    double maxAttackSeconds = 0.3;

    // Gate: nothing quieter than max(floorDb, noise + noiseMarginDb) is a sound; noise is a low percentile of the
    // envelope, low enough to find the floor in a dense take. A take whose loudest frame is under noise +
    // noiseMarginDb is all noise.
    float floorDb = -60;
    float noiseMarginDb = 12;
    float noisePercentile = 0.01f;

    float pulseDb = 6; // rise and fall that make an envelope peak: an onset candidate or a trill pulse

    // A new gesture needs the energy to fall splitDipDb below the current one's peak, then rise splitRiseDb.
    float splitDipDb = 12;
    float splitRiseDb = 6;
    // Onsets closer than this to a gesture's onset belong to it (consonant into vowel).
    double minGestureSeconds = 0.07;
    // A sound releaseDb or more below the gesture before it, starting within closureSeconds of that gesture's energy
    // falling splitDipDb, is its closing consonant.
    float releaseDb = -18;
    double closureSeconds = 0.1;
    // A gesture ends where its energy falls this far below its peak for good, or at the next onset.
    float endDb = -30;

    // Dropped: gestures loudnessFloorDb below the loudest (clicks), and those breathDb below it that take longer than
    // breathAttackSeconds to peak (breaths).
    float loudnessFloorDb = -30;
    float breathDb = -12;
    double breathAttackSeconds = 0.08;

    // Trills: at least minTrillPulses pulses at minTrillHz..maxTrillHz, longest/shortest interval <= trillRegularity.
    double minTrillHz = 14;
    double maxTrillHz = 45;
    int minTrillPulses = 4;
    double trillRegularity = 1.5;
};

std::unique_ptr<Segmenter> makeSegmenter(const SegmenterConfig& config);

}
