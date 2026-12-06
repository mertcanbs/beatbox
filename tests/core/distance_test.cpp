#include <beatbox/types.h>

#include <catch2/catch_test_macros.hpp>

using namespace beatbox;

namespace {

Descriptor sound(float brightness, float noisiness) {
    Descriptor d;
    d.brightness = brightness;
    d.attackBrightness = brightness;
    d.noisiness = noisiness;
    d.bands.fill(0.25f);
    return d;
}

}

TEST_CASE("distance basics") {
    const Descriptor dark = sound(0.2f, 0.1f);
    const Descriptor darkish = sound(0.25f, 0.1f);
    const Descriptor bright = sound(0.9f, 0.9f);

    CHECK(distance(dark, dark) == 0.0f);
    CHECK(distance(dark, bright) > 0.0f);
    CHECK(distance(dark, bright) == distance(bright, dark));
    CHECK(distance(dark, darkish) < distance(dark, bright));
}
