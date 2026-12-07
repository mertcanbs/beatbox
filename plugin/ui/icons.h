#pragma once

#include <juce_graphics/juce_graphics.h>

// Vector icons, each filling the given square. No glyphs: the default font may not have them.
namespace beatbox::icons {

juce::Path play(juce::Rectangle<float> r);
juce::Path pause(juce::Rectangle<float> r);
juce::Path stop(juce::Rectangle<float> r);
juce::Path speaker(juce::Rectangle<float> r);  // audition: hear your own sound
juce::Path dragDown(juce::Rectangle<float> r); // arrow into a tray: drag the MIDI out
juce::Path dots(juce::Rectangle<float> r);     // the menu

}
