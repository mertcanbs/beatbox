#pragma once

#include "beatbox/stages.h"

#include <memory>

namespace beatbox {

struct RhythmFinderConfig {
    double fallbackBpm = 120; // too few onsets to measure
    double minBpm = 60;       // search range
    double maxBpm = 200;
    double preferredMinBpm = 80; // no tempo penalty inside this range
    double preferredMaxBpm = 130;
    double tempoPriorOctaves = 0.5; // Gaussian falloff outside the preferred range, in octaves
    double tempoStep = 0.005;       // relative step of the coarse tempo search
    double timingSigma = 0.025;     // s, kernel width: how loosely an onset may sit on a grid line
    double inlierSeconds = 0.06;    // s, onsets further off their grid line do not pull the tempo fit
    double searchSeconds = 12;      // s from the first onset seen by the coarse search; the fit extends to the rest
    float loudnessFloor = 0.3f;     // weight of a silent onset; the loudest weighs 1

    // Metrical weight of each grid position: how much an onset there supports the candidate pulse.
    float beatWeight = 1;
    float eighthWeight = 0.7f;
    float sixteenthWeight = 0.45f;
    float tripletWeight = 0.6f;      // 1/3 and 2/3 of a beat
    float tripletSixthWeight = 0.3f; // 1/6, 1/2, 5/6 of a beat
    float accentWeight = 1;          // bonus for loud onsets on beats and soft ones between: settles even streams
    float closureWeight = 0.08f;     // bonus for tempos at which the take ends in the last beat of a bar
    double closureBeats = 1.25;      // ... that is, at most this many beats before a bar line
    float searchSwing = 0.6f;        // off-beat position of the swing candidate during the tempo search

    float minSwing = 0.54f;     // measured off-beat position below this is straight
    float maxSwing = 0.7f;      // off-beat window for measuring swing: (0.42, maxSwing)
    float feelMargin = 0.02f;   // score a swing or triplet grid needs over straight
    int minOffbeats = 2;        // off-beat onsets needed to measure swing
    float tripletSwing = 0.64f; // measured off-beat position from which triplet feel is considered
    float tripletShare = 0.5f;  // triplet feel needs onsets near 1/3 of a beat, at least this share of off-beat ones

    double onBeatTolerance = 0.125; // beats: an onset this close to a beat is on it
    double pickupOffset = 0.19;     // beats: a first onset further off its beat is a pickup to the next one
    float pickupLoudness = 1.5f;    // on-beat first onsets are a pickup when the next beat is this much louder
    float pickupAccent = 0.8f;      // ... and at least this loud relative to the loudest onset
    double padBars = 1.5;           // round bars up to 1, 2, 4, 8 or a multiple of 4 if this adds at most padBars

    int minOnsets = 4; // fewer: fallback grid, no confidence
    int fullConfidenceOnsets = 8;
    float confidenceGain = 2;      // confidence = gain * relative margin over the best non-octave rival, ...
    float goodScore = 0.3f;        // ... scaled down when the winner's score is below this
    double octaveTolerance = 0.04; // relative: rivals this close to the winner or its octaves are not rivals
};

std::unique_ptr<RhythmFinder> makeRhythmFinder(const RhythmFinderConfig& config);

}
