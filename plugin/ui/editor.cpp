#include "ui/editor.h"

namespace beatbox {

Editor::Editor(juce::AudioProcessor& p) : AudioProcessorEditor(p) { setSize(640, 360); }

void Editor::paint(juce::Graphics& g) {
    g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId));
}

}
