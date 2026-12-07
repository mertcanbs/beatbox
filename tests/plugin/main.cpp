#include "processor/profile_store.h"

#include <catch2/catch_session.hpp>

#include <juce_events/juce_events.h>

// JUCE needs a MessageManager for change broadcasts, timers and parameter attachments. Nothing dispatches it: tests
// poll instead.
int main(int argc, char* argv[]) {
    const juce::ScopedJuceInitialiser_GUI juce;
    // No profile unless a test asks for one: the user's own is never read or written, and results do not depend on it.
    beatbox::ProfileStore::overrideDefaultFile({});
    return Catch::Session().run(argc, argv);
}
