#include "ui/controls.h"

#include "ui/icons.h"
#include "ui/theme.h"

#include <cmath>

namespace beatbox {

namespace {

constexpr int kGap = 8; // icon to label

int textWidth(const juce::String& s, const juce::Font& f) { return juce::GlyphArrangement::getStringWidthInt(f, s); }

}

FlatButton::FlatButton(const juce::String& title, IconFn fn, const juce::String& text)
    : Button(title), icon(fn), label(text), colour(theme::text) {
    setTitle(title);
    setWantsKeyboardFocus(false);
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

int FlatButton::preferredWidth(int height) const {
    const int pad = label.isEmpty() ? 0 : 12;
    return (icon != nullptr ? (label.isEmpty() ? height : juce::roundToInt(iconSize) + kGap) : 0)
           + (label.isEmpty() ? 0 : textWidth(label, theme::font(theme::kBody, true))) + 2 * pad;
}

void FlatButton::paintButton(juce::Graphics& g, bool highlighted, bool down) {
    auto area = getLocalBounds().toFloat();
    const bool on = getToggleState();
    if (on || highlighted) {
        g.setColour(theme::raised.brighter(on && highlighted ? 0.15f : on ? 0.08f : 0.0f));
        g.fillRoundedRectangle(area, std::min(area.getHeight() / 2, 10.0f));
    }
    const auto c = !isEnabled()            ? theme::faint
                   : on || highlighted     ? colour
                   : colour == theme::text ? theme::text.withAlpha(0.82f)
                                           : colour;
    g.setColour(down ? c.darker(0.2f) : c);
    if (label.isEmpty()) {
        if (icon != nullptr)
            g.fillPath(icon(area.withSizeKeepingCentre(iconSize, iconSize)));
        return;
    }
    g.setFont(theme::font(theme::kBody, true));
    if (icon == nullptr) {
        g.drawText(label, area, juce::Justification::centred, false);
        return;
    }
    area.reduce(12, 0);
    {
        g.fillPath(icon(area.removeFromLeft(iconSize).withSizeKeepingCentre(iconSize, iconSize)));
        area.removeFromLeft(kGap);
    }
    g.drawText(label, area, juce::Justification::centredLeft, false);
}

RecordButton::RecordButton() : Button("Record") {
    setTitle("Record");
    setTooltip("Record your beat");
    setWantsKeyboardFocus(false);
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

void RecordButton::setRecording(bool on) {
    if (recording == on)
        return;
    recording = on;
    level = 0;
    setTitle(on ? "Stop" : "Record");
    setTooltip(on ? "Stop and hear it" : "Record your beat");
    repaint();
}

void RecordButton::setLevel(float linear) {
    const float db = linear > 0 ? 20 * std::log10(linear) : -100;
    const float target = juce::jlimit(0.0f, 1.0f, (db + 54) / 54);
    const float next = std::max(target, level * 0.86f); // quick up, gentle fall: a breath, not a flicker
    if (std::abs(next - level) > 0.004f) {
        level = next;
        repaint();
    }
}

int RecordButton::preferredWidth(int height) const {
    return height + 12 + textWidth("Record", theme::font(theme::kBody, true)) + 6;
}

void RecordButton::paintButton(juce::Graphics& g, bool highlighted, bool down) {
    const auto bounds = getLocalBounds().toFloat();
    const float d = bounds.getHeight() - 8; // room for the halo
    const auto disc = juce::Rectangle<float>(4, (bounds.getHeight() - d) / 2, d, d);
    const auto red = !isEnabled()  ? theme::record.withAlpha(0.35f)
                     : highlighted ? theme::record.brighter(0.12f)
                                   : theme::record;
    if (recording) {
        g.setColour(theme::record.withAlpha(0.18f + 0.3f * level));
        g.fillEllipse(disc.expanded(1 + 3 * level));
        g.setColour(red);
        g.fillEllipse(disc.reduced(3));
        g.setColour(theme::text);
        g.fillPath(icons::stop(disc.withSizeKeepingCentre(d * 0.62f, d * 0.62f)));
    } else {
        g.setColour(red.withAlpha(0.22f));
        g.drawEllipse(disc.reduced(0.75f), 1.5f);
        g.setColour(down ? red.darker(0.2f) : red);
        g.fillEllipse(disc.reduced(5));
    }
    g.setColour(isEnabled() ? theme::text : theme::muted);
    g.setFont(theme::font(theme::kBody, true));
    g.drawText(recording ? "Stop" : "Record", bounds.withLeft(disc.getRight() + 12), juce::Justification::centredLeft,
               false);
}

MidiHandle::MidiHandle(std::function<juce::File()> fn) : exporter(std::move(fn)) {
    setTitle("MIDI");
    setDescription("Drag onto a track");
    setTooltip("Drag onto a track");
    setMouseCursor(juce::MouseCursor::DraggingHandCursor);
}

int MidiHandle::preferredWidth() const {
    return 14 + 18 + kGap + textWidth("MIDI", theme::font(theme::kBody, true)) + 16;
}

void MidiHandle::paint(juce::Graphics& g) {
    auto area = getLocalBounds().toFloat();
    const bool hot = isMouseOver(true) || dragging;
    g.setColour(theme::text.withAlpha(hot ? 0.16f : 0.09f));
    g.fillRoundedRectangle(area, area.getHeight() / 2);
    area.reduce(14, 0);
    area.removeFromRight(2);
    g.setColour(theme::text);
    g.fillPath(icons::dragDown(area.removeFromLeft(18).withSizeKeepingCentre(18, 18)));
    area.removeFromLeft(kGap);
    g.setFont(theme::font(theme::kBody, true));
    g.drawText("MIDI", area, juce::Justification::centredLeft, false);
}

void MidiHandle::mouseDown(const juce::MouseEvent&) { dragging = false; }

void MidiHandle::mouseDrag(const juce::MouseEvent& e) {
    if (dragging || e.getDistanceFromDragStart() < 4)
        return;
    dragging = true;
    repaint();
    if (const auto file = exporter(); file != juce::File())
        juce::DragAndDropContainer::performExternalDragDropOfFiles({file.getFullPathName()}, false, this,
                                                                   [safe = SafePointer(this)] {
                                                                       if (safe != nullptr) {
                                                                           safe->dragging = false;
                                                                           safe->repaint();
                                                                       }
                                                                   });
}

void MidiHandle::mouseUp(const juce::MouseEvent&) {
    dragging = false;
    repaint();
}

std::unique_ptr<juce::AccessibilityHandler> MidiHandle::createAccessibilityHandler() {
    return std::make_unique<juce::AccessibilityHandler>(*this, juce::AccessibilityRole::image);
}

}
