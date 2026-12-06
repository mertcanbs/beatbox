#pragma once

#include "beatbox/stages.h"

#include <memory>

namespace beatbox {

// Beats are quarter notes, windows in seconds, dial positions 0 (literal) .. 1 (produced).
struct ArrangerConfig {
    float quantiseFull = 0.5f; // quantise strength rises smoothly from 0 at literal to 1 here
    double finePenalty = 0.06; // beats a sparse onset pays to snap to 16ths; 3x for 32nds (triplets alike)
    double denseRatio = 1.25;  // a finer step is free when both neighbouring onsets are within this many of its steps
    double wrapBeats = 0.5;    // notes this close outside the loop wrap around it; farther ones are dropped
    double mergeBeats = 1.0 / 96; // one drum closer than this to itself is one hit
    float velocityFloor = 16;     // performed velocity of a loudness-0 gesture; loudness 1 is 127
    float dynamicsFull = 0.5f;    // dial where dynamics are fully evened per drum
    float accentStart = 0.25f;
    float accentFull = 1.0f;
    float producedPeak = 108; // evened velocity of the loudest drum's typical hit
    float accentDepth =
        14; // added on the bar's downbeat, 0.6 of it on other beats, half of it taken off finer positions
    float ghostRatio = 0.55f; // snare hits quieter than this share of the snare's median stay ghosts
    float ghostVelocity = 40;
    double flamWindow = 0.04;
    double flamGrace = 0.025; // grace leads the main note by this at produced
    float graceRatio = 0.5f;  // grace velocity relative to its main note at produced
    double doubleTriggerWindow = 0.06;
    float doubleTriggerRatio = 0.5f; // a same-voice retrigger quieter than this share of the previous hit is spurious
    float doubleTriggerFade = 0.3f;  // spurious hits fade out from here and are gone at quantiseFull
    float rollSwitch = 0.5f;         // below: one note per pulse; from here: an even drummer's roll
    double minRollInterval = 0.045;  // fastest even roll stroke
    float rollStartRatio = 0.45f;    // first stroke's velocity relative to the landing note
    double shortLength = 0.25;       // beats, every drum but open hat and crash
    float fillStart = 0.75f;         // hat gaps under kick and snare fade in from here
    float fillFull = 0.85f;
    float steadyStart = 0.875f; // steady hats when there is no hat at all
    float steadyFull = 0.95f;
    int fillMinHits = 3;
    float fillMinOccupancy = 0.4f; // share of hat-lattice slots the hat must play
    float fillCoverage = 0.85f;    // share of slots hat plus kick and snare must cover
    double slowBpm = 85;           // below this steady hats are 16ths (sextuplets), else 8ths (triplets)
    float impliedHatVelocity = 80;
};

std::unique_ptr<Arranger> makeArranger(const ArrangerConfig& config);

}
