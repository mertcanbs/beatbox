#include <catch2/catch_session.hpp>

#include <juce_events/juce_events.h>

// JUCE needs a MessageManager for change broadcasts, timers and parameter attachments. Nothing dispatches it: tests
// poll instead.
int main(int argc, char* argv[]) {
    const juce::ScopedJuceInitialiser_GUI juce;
    return Catch::Session().run(argc, argv);
}
