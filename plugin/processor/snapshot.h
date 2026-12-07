#pragma once

#include <beatbox/types.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace beatbox {

using Overrides = std::vector<std::optional<Drum>>; // per voice

// One immutable engine result. Every new take or setting change publishes a new Snapshot with a higher revision;
// revisions of the same take share `take` and `analysis` (same pointers), so a changed analysis pointer means a new
// take. settings.dial is the dial value the pattern was arranged with.
struct Snapshot {
    std::shared_ptr<const Take> take; // at the rate it was captured or decoded at
    std::shared_ptr<const Analysis> analysis;
    std::optional<HostTiming> host; // host transport at the take's first sample, if it was running
    ArrangeSettings settings;
    Overrides corrections; // the user's own reassignments; settings.overrides also holds a restored project's pins
    Pattern pattern;
    std::uint64_t revision = 0;
};

}
