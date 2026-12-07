#include "ui/popover.h"

#include "processor/parameters.h"
#include "ui/theme.h"

namespace beatbox {

namespace {

constexpr int kPad = 12;
constexpr int kChipW = 96;
constexpr int kChipH = 30;
constexpr int kChipGap = 6;
constexpr int kRow = 34;
constexpr int kDivider = 9;
constexpr int kPanelWidth = 260;

class Chip final : public juce::Button {
public:
    Chip(Drum d, bool current) : Button(theme::drumName(d)), drum(d) {
        setTitle(theme::drumName(d));
        setToggleState(current, juce::dontSendNotification);
        setWantsKeyboardFocus(false);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }

    void paintButton(juce::Graphics& g, bool highlighted, bool down) override {
        const auto area = getLocalBounds().toFloat();
        const bool on = getToggleState();
        const auto c = theme::drumColour(drum);
        if (on || highlighted) {
            g.setColour(on ? c.withAlpha(down ? 0.3f : 0.2f) : theme::text.withAlpha(down ? 0.12f : 0.07f));
            g.fillRoundedRectangle(area, 8);
        }
        g.setColour(c);
        g.fillEllipse(area.getX() + 10, area.getCentreY() - 4, 8, 8);
        g.setColour(on ? c.brighter(0.3f) : theme::text);
        g.setFont(theme::font(theme::kBody, on));
        g.drawText(theme::drumName(drum), area.withTrimmedLeft(26), juce::Justification::centredLeft, false);
    }

    const Drum drum;
};

}

Popover::Popover() {
    setWantsKeyboardFocus(true);
    setVisible(false);
}

void Popover::show(std::unique_ptr<juce::Component> c, juce::Rectangle<int> anchor) {
    close();
    content = std::move(c);
    const auto bounds = getLocalBounds().reduced(8);
    const int w = content->getWidth();
    const int h = content->getHeight();
    const int below = anchor.getBottom() + 6;
    const int y = below + h <= bounds.getBottom() ? below : std::max(bounds.getY(), anchor.getY() - 6 - h);
    panel = juce::Rectangle<int>(anchor.getX(), y, w, h).constrainedWithin(bounds);
    content->setBounds(panel);
    addAndMakeVisible(*content);
    setVisible(true);
    toFront(true);
    if (isShowing())
        grabKeyboardFocus();
    repaint();
}

void Popover::close() {
    if (content == nullptr)
        return;
    removeChildComponent(content.get());
    content.reset();
    setVisible(false);
}

void Popover::paint(juce::Graphics& g) {
    if (content == nullptr)
        return;
    g.fillAll(juce::Colours::black.withAlpha(0.22f));
    const auto p = panel.toFloat();
    juce::DropShadow(juce::Colours::black.withAlpha(0.45f), 18, {0, 6}).drawForRectangle(g, panel);
    g.setColour(theme::raised);
    g.fillRoundedRectangle(p, 10);
}

void Popover::mouseDown(const juce::MouseEvent& e) {
    if (!panel.contains(e.getPosition()))
        close();
}

bool Popover::keyPressed(const juce::KeyPress& key) {
    if (key != juce::KeyPress::escapeKey)
        return false;
    close();
    return true;
}

DrumPicker::DrumPicker(Drum current, std::function<void(Drum)> choose) {
    setTitle("Choose a drum");
    for (int d = 0; d < kDrumCount; ++d) {
        const auto drum = static_cast<Drum>(d);
        auto chip = std::make_unique<Chip>(drum, drum == current);
        chip->onClick = [choose, drum] { choose(drum); };
        addAndMakeVisible(*chip);
        chips.push_back(std::move(chip));
    }
    setSize(2 * kPad + 3 * kChipW + 2 * kChipGap, 2 * kPad + 4 * kChipH + 3 * kChipGap);
}

void DrumPicker::resized() {
    // Rows by family: kick; snare, rim; hats, crash; toms.
    static constexpr Drum layout[4][3] = {{Drum::Kick, Drum::Kick, Drum::Kick},
                                          {Drum::Snare, Drum::Rim, Drum::Rim},
                                          {Drum::ClosedHat, Drum::OpenHat, Drum::Crash},
                                          {Drum::TomHigh, Drum::TomMid, Drum::TomLow}};
    static constexpr int counts[4] = {1, 2, 3, 3};
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < counts[r]; ++c)
            chips[static_cast<size_t>(layout[r][c])]->setBounds(kPad + c * (kChipW + kChipGap),
                                                                kPad + r * (kChipH + kChipGap), kChipW, kChipH);
}

// An on/off switch.
class SettingsPanel::Switch final : public juce::ToggleButton {
public:
    Switch() : ToggleButton("Preview drums") {
        setTitle("Preview drums");
        setWantsKeyboardFocus(false);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }

    void paintButton(juce::Graphics& g, bool highlighted, bool) override {
        const auto area = getLocalBounds().toFloat().withSizeKeepingCentre(36, 20);
        const bool on = getToggleState();
        g.setColour(on ? theme::text.withAlpha(highlighted ? 0.95f : 0.85f)
                       : theme::faint.brighter(highlighted ? 0.2f : 0));
        g.fillRoundedRectangle(area, 10);
        g.setColour(on ? theme::raised : theme::text.withAlpha(0.8f));
        g.fillEllipse(area.reduced(3).withWidth(14).withX(on ? area.getRight() - 17 : area.getX() + 3));
    }
};

// A text button on the panel; a strong one sits on a pill.
class SettingsPanel::Action final : public juce::Button {
public:
    Action(const juce::String& text, juce::Justification j, bool isStrong)
        : Button(text), justification(j), strong(isStrong) {
        setTitle(text);
        setWantsKeyboardFocus(false);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }

    void paintButton(juce::Graphics& g, bool highlighted, bool down) override {
        const auto area = getLocalBounds().toFloat();
        if (strong || highlighted) {
            g.setColour(theme::text.withAlpha((strong ? 0.12f : 0.0f) + (down ? 0.12f : highlighted ? 0.07f : 0.0f)));
            g.fillRoundedRectangle(area, 8);
        }
        g.setColour(theme::text);
        g.setFont(theme::font(theme::kBody, strong));
        g.drawText(getName(), area.reduced(justification == juce::Justification::centred ? 0.0f : 4.0f, 0),
                   justification, false);
    }

private:
    const juce::Justification justification;
    const bool strong;
};

SettingsPanel::SettingsPanel(juce::AudioProcessorValueTreeState& parameters, std::function<void()> forget)
    : toggle(std::make_unique<Switch>()),
      forgetRow(std::make_unique<Action>("Forget my sounds", juce::Justification::centredLeft, false)),
      cancel(std::make_unique<Action>("Cancel", juce::Justification::centred, false)),
      confirm(std::make_unique<Action>("Forget", juce::Justification::centred, true)) {
    setTitle("Settings");
    toggle->setTooltip("Hear the pattern on built-in drums");
    addAndMakeVisible(*toggle);
    level.setSliderStyle(juce::Slider::LinearHorizontal);
    level.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    level.setTitle("Preview level");
    level.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    addAndMakeVisible(level);
    toggleAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        parameters, param::preview.getParamID(), *toggle);
    levelAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        parameters, param::previewLevel.getParamID(), level);
    toggle->onStateChange = [this] { level.setEnabled(toggle->getToggleState()); };
    level.setEnabled(toggle->getToggleState());

    forgetRow->setTooltip("Unlearn the drums you taught Beatbox for your sounds");
    forgetRow->onClick = [this] { setConfirming(true); };
    cancel->onClick = [this] { setConfirming(false); };
    confirm->onClick = std::move(forget);
    addAndMakeVisible(*forgetRow);
    addChildComponent(*cancel);
    addChildComponent(*confirm);
    setSize(kPanelWidth, 2 * kPad + 3 * kRow + kDivider);
}

SettingsPanel::~SettingsPanel() = default;

void SettingsPanel::setConfirming(bool on) {
    askForget = on;
    for (juce::Component* c : {static_cast<juce::Component*>(toggle.get()), static_cast<juce::Component*>(&level),
                               static_cast<juce::Component*>(forgetRow.get())})
        c->setVisible(!on);
    cancel->setVisible(on);
    confirm->setVisible(on);
    repaint();
}

void SettingsPanel::paint(juce::Graphics& g) {
    if (askForget) {
        const int w = getWidth() - 2 * kPad - 8;
        g.setColour(theme::text);
        g.setFont(theme::font(theme::kBody, true));
        g.drawText("Forget your sounds?", kPad + 4, kPad, w, kRow, juce::Justification::centredLeft, false);
        g.setColour(theme::muted);
        g.setFont(theme::font(theme::kSmall));
        g.drawFittedText("New takes forget the drums you taught. Saved projects keep their lanes.", kPad + 4,
                         kPad + kRow, w, kRow + 4, juce::Justification::topLeft, 2, 1.0f);
        return;
    }
    g.setFont(theme::font(theme::kBody));
    g.setColour(theme::text);
    g.drawText("Preview drums", kPad + 4, kPad, 140, kRow, juce::Justification::centredLeft, false);
    g.setColour(level.isEnabled() ? theme::text : theme::muted);
    g.drawText("Level", kPad + 4, kPad + kRow, 60, kRow, juce::Justification::centredLeft, false);
    g.setColour(theme::faint);
    g.fillRect(kPad + 4, kPad + 2 * kRow + kDivider / 2, getWidth() - 2 * kPad - 8, 1);
}

void SettingsPanel::resized() {
    toggle->setBounds(getWidth() - kPad - 48, kPad, 48, kRow);
    level.setBounds(kPad + 64, kPad + kRow, getWidth() - 2 * kPad - 64, kRow);
    forgetRow->setBounds(kPad, kPad + 2 * kRow + kDivider, getWidth() - 2 * kPad, kRow);
    const int y = getHeight() - kPad - 30;
    confirm->setBounds(getWidth() - kPad - 84, y, 84, 30);
    cancel->setBounds(confirm->getX() - 6 - 84, y, 84, 30);
}

}
