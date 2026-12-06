#pragma once

#include "beatbox/stages.h"

#include <memory>

namespace beatbox {

struct SegmenterConfig {
    double frameSeconds = 0.01; // RMS frame length
    float onDb = -30;           // relative to the loudest frame: a louder frame starts a gesture
    float offDb = -40;          // relative to the loudest frame: a quieter frame ends it
    float floorDb = -60;        // absolute: frames below are silence whatever the take's level
};

std::unique_ptr<Segmenter> makeSegmenter(const SegmenterConfig& config);

}
