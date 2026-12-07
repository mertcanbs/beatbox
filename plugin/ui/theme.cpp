#include "ui/theme.h"

#include <algorithm>

namespace beatbox::theme {

juce::Font font(float height, bool bold) {
    return juce::Font(juce::FontOptions(height, bold ? juce::Font::bold : juce::Font::plain));
}

juce::Colour drumColour(Drum drum) noexcept {
    switch (drum) {
    case Drum::Kick:
        return juce::Colour(0xfff4b04f); // amber
    case Drum::Snare:
    case Drum::Rim:
        return juce::Colour(0xff62bdf6); // sky
    case Drum::ClosedHat:
    case Drum::OpenHat:
    case Drum::Crash:
        return juce::Colour(0xff6edcae); // mint
    case Drum::TomHigh:
    case Drum::TomMid:
    case Drum::TomLow:
        return juce::Colour(0xffb69cf8); // violet
    }
    return text;
}

const char* drumName(Drum drum) noexcept {
    static constexpr const char* names[kDrumCount] = {"Kick",     "Snare",   "Rim",     "Hi-hat", "Open hat",
                                                      "High tom", "Mid tom", "Low tom", "Crash"};
    return names[static_cast<int>(drum)];
}

LookAndFeel::LookAndFeel() {
    setColour(juce::ResizableWindow::backgroundColourId, background);
    setColour(juce::TooltipWindow::backgroundColourId, raised);
    setColour(juce::TooltipWindow::textColourId, text);
    setColour(juce::TooltipWindow::outlineColourId, juce::Colours::transparentBlack);
    setColour(juce::Slider::thumbColourId, text);
    setColour(juce::Slider::trackColourId, faint);
}

void LookAndFeel::drawLinearSlider(juce::Graphics& g, int x, int y, int width, int height, float sliderPos, float,
                                   float, juce::Slider::SliderStyle, juce::Slider& slider) {
    const auto area = juce::Rectangle<int>(x, y, width, height).toFloat();
    const float cy = area.getCentreY();
    const float thumb = std::min(20.0f, area.getHeight());
    const bool hot = slider.isMouseOverOrDragging() && slider.isEnabled();
    if (!slider.isEnabled())
        g.beginTransparencyLayer(0.35f);
    g.setColour(faint);
    g.fillRoundedRectangle(area.getX(), cy - 2, area.getWidth(), 4, 2);
    if (slider.getProperties()[kCentreTick])
        g.fillRoundedRectangle(area.getCentreX() - 1, cy - 6, 2, 12, 1);
    const juce::Rectangle<float> knob(sliderPos - thumb / 2, cy - thumb / 2, thumb, thumb);
    g.setColour(juce::Colours::black.withAlpha(0.35f));
    g.fillEllipse(knob.translated(0, 1.5f).expanded(1));
    g.setColour(hot ? juce::Colours::white : text);
    g.fillEllipse(knob);
    if (slider.hasKeyboardFocus(false)) {
        g.setColour(text.withAlpha(0.4f));
        g.drawEllipse(knob.expanded(3), 1.5f);
    }
    if (!slider.isEnabled())
        g.endTransparencyLayer();
}

void LookAndFeel::drawCornerResizer(juce::Graphics& g, int w, int h, bool over, bool dragging) {
    g.setColour((over || dragging ? muted : faint));
    for (int i = 1; i <= 2; ++i) {
        const float d = static_cast<float>(i) * 4.5f;
        g.fillEllipse(static_cast<float>(w) - d - 2.5f, static_cast<float>(h) - 4.5f, 2.2f, 2.2f);
        g.fillEllipse(static_cast<float>(w) - 4.5f, static_cast<float>(h) - d - 2.5f, 2.2f, 2.2f);
    }
    g.fillEllipse(static_cast<float>(w) - 9, static_cast<float>(h) - 9, 2.2f, 2.2f);
}

juce::Rectangle<int> LookAndFeel::getTooltipBounds(const juce::String& tipText, juce::Point<int> screenPos,
                                                   juce::Rectangle<int> parentArea) {
    const int w = juce::GlyphArrangement::getStringWidthInt(font(kSmall), tipText) + 20;
    const int h = 26;
    return juce::Rectangle<int>(screenPos.x > parentArea.getCentreX() ? screenPos.x - (w + 12) : screenPos.x + 16,
                                screenPos.y > parentArea.getCentreY() ? screenPos.y - (h + 8) : screenPos.y + 18, w, h)
        .constrainedWithin(parentArea);
}

void LookAndFeel::drawTooltip(juce::Graphics& g, const juce::String& tip, int width, int height) {
    const auto area = juce::Rectangle<int>(width, height).toFloat();
    g.setColour(raised);
    g.fillRoundedRectangle(area, 6);
    g.setColour(text);
    g.setFont(font(kSmall));
    g.drawText(tip, area, juce::Justification::centred, false);
}

}
