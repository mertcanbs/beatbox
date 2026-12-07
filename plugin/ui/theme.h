#pragma once

#include <beatbox/types.h>

#include <juce_gui_basics/juce_gui_basics.h>

// The look: one dark warm-neutral ground, one colour per drum family, red only for record. One typeface, three sizes.
namespace beatbox::theme {

inline const juce::Colour background{0xff1c1a18};
inline const juce::Colour raised{0xff272421}; // popovers, lane tracks on hover
inline const juce::Colour text{0xffeee8df};
inline const juce::Colour muted{0xff9b948a}; // secondary text, ~6:1 on background
inline const juce::Colour faint{0xff4a4540}; // grid, tracks
inline const juce::Colour record{0xffef4f4a};

inline constexpr float kSmall = 13.0f;
inline constexpr float kBody = 15.0f;
inline constexpr float kLarge = 19.0f;

inline const juce::Identifier kCentreTick{"centreTick"}; // slider property: mark the middle of the track

juce::Font font(float height, bool bold = false);

juce::Colour drumColour(Drum drum) noexcept;
const char* drumName(Drum drum) noexcept;

// Colours and the slider for JUCE's own widgets.
class LookAndFeel final : public juce::LookAndFeel_V4 {
public:
    LookAndFeel();

    void drawLinearSlider(juce::Graphics&, int x, int y, int width, int height, float sliderPos, float minSliderPos,
                          float maxSliderPos, juce::Slider::SliderStyle, juce::Slider&) override;
    int getSliderThumbRadius(juce::Slider&) override { return 10; }
    void drawCornerResizer(juce::Graphics&, int w, int h, bool isMouseOver, bool isMouseDragging) override;
    juce::Rectangle<int> getTooltipBounds(const juce::String& tipText, juce::Point<int> screenPos,
                                          juce::Rectangle<int> parentArea) override;
    void drawTooltip(juce::Graphics&, const juce::String& text, int width, int height) override;
};

}
