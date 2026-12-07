#include "ui/stage.h"

#include "ui/icons.h"
#include "ui/theme.h"

#include <algorithm>
#include <cmath>

namespace beatbox {

namespace {

constexpr float kSameDrumGap = 4;
constexpr float kGroupGap = 12;
constexpr float kMinRow = 16;
constexpr float kMaxRow = 46; // at the default size; more in a taller window
constexpr double kPulseSeconds = 0.22;
constexpr float kSilence = 1e-4f;   // -80 dB: a live microphone never sits this low
constexpr double kNoInputMs = 1500; // that long without signal or without samples, and we say so

double nowMs() { return juce::Time::getMillisecondCounterHiRes(); }

float toMeter(float linear) {
    const float db = linear > 0 ? 20 * std::log10(linear) : -100;
    return juce::jlimit(0.0f, 1.0f, (db + 60) / 60);
}

juce::Path chevron(juce::Rectangle<float> r) {
    juce::Path p;
    p.startNewSubPath(r.getX(), r.getY() + r.getHeight() * 0.3f);
    p.lineTo(r.getCentreX(), r.getY() + r.getHeight() * 0.7f);
    p.lineTo(r.getRight(), r.getY() + r.getHeight() * 0.3f);
    juce::Path out;
    juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath(out, p);
    return out;
}

}

// A lane's drum name; clicked, it offers the other drums.
class Stage::LaneName final : public juce::Button {
public:
    LaneName(Drum d) : Button(theme::drumName(d)), drum(d) {
        setTitle(juce::String(theme::drumName(d)) + " lane");
        setDescription("Click to change the drum");
        setTooltip("Click to change the drum");
        setWantsKeyboardFocus(false);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }

    void paintButton(juce::Graphics& g, bool highlighted, bool down) override {
        const auto f = theme::font(theme::kBody, true);
        const auto name = juce::String(theme::drumName(drum));
        const float w = juce::GlyphArrangement::getStringWidth(f, name);
        auto area = getLocalBounds().toFloat();
        if (highlighted || down) {
            g.setColour(theme::raised);
            g.fillRoundedRectangle(area.withWidth(std::min(area.getWidth(), w + 34)), 7);
        }
        const auto c = theme::drumColour(drum);
        g.setColour(down ? c.darker(0.2f) : c);
        g.setFont(f);
        g.drawText(name, area.withTrimmedLeft(8), juce::Justification::centredLeft, false);
        g.setColour(highlighted ? c : c.withAlpha(0.45f));
        g.fillPath(chevron(juce::Rectangle<float>(8 + w + 6, area.getCentreY() - 4, 8, 8)));
    }

    const Drum drum;
};

Stage::Stage() { setOpaque(false); }

Stage::~Stage() = default;

void Stage::setMode(Mode m) {
    if (current == m)
        return;
    current = m;
    if (m == Mode::Recording) {
        history.fill(0);
        pendingPeak = 0;
        seconds = 0;
        advancedAt = heardAt = nowMs();
        silent = false;
    }
    for (auto& c : laneControls)
        c->setVisible(m == Mode::Ready);
    repaint();
}

void Stage::setSnapshot(std::shared_ptr<const Snapshot> snap) {
    snapshot = std::move(snap);
    auto next = snapshot ? lanesOf(snapshot->pattern) : std::vector<Lane>{};
    const bool sameRows = std::equal(next.begin(), next.end(), lanes.begin(), lanes.end(),
                                     [](const Lane& a, const Lane& b) { return a.sameRow(b); });
    lanes = std::move(next);
    if (!sameRows)
        rebuildLaneControls();
    repaint();
}

void Stage::rebuildLaneControls() {
    laneControls.clear();
    for (const auto& lane : lanes) {
        if (lane.implied())
            continue;
        auto name = std::make_unique<LaneName>(lane.drum);
        name->onClick = [this, voice = lane.voice, drum = lane.drum, n = name.get()] {
            if (onPickDrum)
                onPickDrum(voice, drum, n->getBounds());
        };
        auto hear = std::make_unique<FlatButton>("Hear your sound", icons::speaker);
        hear->setTooltip("Hear your sound");
        hear->setColour(theme::muted);
        hear->setIconSize(16);
        hear->onClick = [this, voice = lane.voice] {
            if (onAudition)
                onAudition(voice);
        };
        laneControls.push_back(std::move(name));
        laneControls.push_back(std::move(hear));
    }
    for (auto& c : laneControls)
        addChildComponent(*c);
    layoutLanes();
    for (auto& c : laneControls)
        c->setVisible(current == Mode::Ready);
}

void Stage::layoutLanes() {
    rows.assign(lanes.size(), {});
    if (lanes.empty())
        return;
    float gaps = 0;
    for (size_t i = 1; i < lanes.size(); ++i)
        gaps += lanes[i].drum == lanes[i - 1].drum ? kSameDrumGap : kGroupGap;
    const auto h = static_cast<float>(getHeight());
    const float row = juce::jlimit(kMinRow, std::max(kMaxRow, h / 7), (h - gaps) / static_cast<float>(lanes.size()));
    const float total = row * static_cast<float>(lanes.size()) + gaps;
    float y = std::max(0.0f, std::floor((h - total) / 2));
    size_t control = 0;
    for (size_t i = 0; i < lanes.size(); ++i) {
        if (i > 0)
            y += lanes[i].drum == lanes[i - 1].drum ? kSameDrumGap : kGroupGap;
        rows[i] = {y, row};
        if (!lanes[i].implied() && control + 1 < laneControls.size()) {
            const int top = juce::roundToInt(y);
            const int height = juce::roundToInt(row);
            const int button = std::min(28, height);
            laneControls[control]->setBounds(0, top, kLabelWidth - 40, height);
            laneControls[control + 1]->setBounds(kLabelWidth - 12 - button - 2, top + (height - button) / 2, button,
                                                 button);
            control += 2;
        }
        y += row;
    }
}

void Stage::resized() { layoutLanes(); }

juce::String Stage::getTooltip() {
    if (current != Mode::Ready)
        return {};
    const auto at = getMouseXYRelative().toFloat();
    if (at.x >= static_cast<float>(gridX()))
        return {};
    for (size_t i = 0; i < lanes.size(); ++i)
        if (lanes[i].implied() && at.y >= rows[i].y && at.y < rows[i].y + rows[i].height)
            return "Added by the dial";
    return {};
}

float Stage::beatX(double beat) const noexcept {
    const int beats = snapshot ? snapshot->pattern.bars * 4 : 4;
    return static_cast<float>(gridX()) + static_cast<float>(beat / beats) * static_cast<float>(getWidth() - gridX());
}

// The area the playhead line and the pulses trailing it cover at a given beat.
juce::Rectangle<int> Stage::playheadStrip(double beat) const {
    if (beat < 0 || !snapshot || rows.empty())
        return {};
    const double pulseBeats = kPulseSeconds * snapshot->pattern.bpm / 60;
    const float left = beatX(beat - pulseBeats) - 24;
    const float right = beatX(beat) + 4;
    return juce::Rectangle<float>(left, 0, right - left, static_cast<float>(getHeight())).getSmallestIntegerContainer();
}

bool Stage::tick(double beat, float peak, double recorded) {
    const double now = nowMs();
    switch (current) {
    case Mode::Recording: {
        pendingPeak = std::max(pendingPeak, peak);
        if (peak > kSilence)
            heardAt = now;
        if (recorded > seconds) {
            seconds = recorded;
            advancedAt = now;
        }
        silent = now - advancedAt > kNoInputMs || now - heardAt > kNoInputMs;
        if ((++frame & 1) == 0) { // a bar every other frame: about 30 a second
            history[historyAt] = toMeter(pendingPeak);
            historyAt = (historyAt + 1) % kHistory;
            pendingPeak = 0;
            repaint();
        }
        return true;
    }
    case Mode::Analysing:
        repaint();
        return true;
    case Mode::Ready: {
        if (juce::exactlyEqual(beat, playhead))
            return beat >= 0;
        const double loop = snapshot ? snapshot->pattern.bars * 4.0 : 4.0;
        for (const double b : {playhead, beat}) {
            repaint(playheadStrip(b));
            if (b >= 0 && snapshot && b < kPulseSeconds * snapshot->pattern.bpm / 60)
                repaint(playheadStrip(b + loop)); // pulses that wrapped past the loop's end
        }
        playhead = beat;
        return beat >= 0;
    }
    case Mode::Empty:
        break;
    }
    return false;
}

void Stage::paint(juce::Graphics& g) {
    switch (current) {
    case Mode::Empty:
        paintEmpty(g);
        break;
    case Mode::Recording:
        paintRecording(g);
        break;
    case Mode::Analysing:
        paintAnalysing(g);
        break;
    case Mode::Ready:
        paintLanes(g);
        break;
    }
}

void Stage::paintEmpty(juce::Graphics& g) {
    const auto area = getLocalBounds().toFloat().withTrimmedLeft(kInset);
    const float cy = area.getCentreY() - 12;
    g.setColour(theme::text);
    g.setFont(theme::font(theme::kLarge, true));
    g.drawText("Hit record and say your beat.", area.withHeight(28).withCentre({area.getCentreX(), cy - 26}),
               juce::Justification::centred, false);

    // An example in the colours it becomes: any sounds will do.
    const std::pair<const char*, Drum> words[] = {
        {"boom", Drum::Kick}, {"ts", Drum::ClosedHat}, {"ka", Drum::Snare}, {"ts", Drum::ClosedHat}};
    const auto f = theme::font(theme::kLarge);
    const float space = 18;
    float width = -space;
    for (const auto& [w, d] : words)
        width += juce::GlyphArrangement::getStringWidth(f, w) + space;
    float x = area.getCentreX() - width / 2;
    g.setFont(f);
    for (const auto& [w, d] : words) {
        const float ww = juce::GlyphArrangement::getStringWidth(f, w);
        g.setColour(theme::drumColour(d));
        g.drawText(w, juce::Rectangle<float>(x, cy + 2, ww + 2, 28), juce::Justification::centredLeft, false);
        x += ww + space;
    }

    g.setColour(theme::muted);
    g.setFont(theme::font(theme::kBody));
    g.drawText("Or drop a recording here.", area.withHeight(22).withCentre({area.getCentreX(), cy + 56}),
               juce::Justification::centred, false);
}

void Stage::paintRecording(juce::Graphics& g) {
    const auto area = getLocalBounds().toFloat().withTrimmedLeft(kInset);
    const float mid = area.getCentreY() + 6;
    const float half = std::min(56.0f, area.getHeight() / 2 - 30);

    const int whole = static_cast<int>(seconds);
    g.setColour(theme::text);
    g.setFont(theme::font(theme::kLarge, true));
    g.drawText(juce::String(whole / 60) + ":" + juce::String(whole % 60).paddedLeft('0', 2),
               area.withHeight(28).withY(mid - half - 44), juce::Justification::centredLeft, false);
    g.setFont(theme::font(theme::kBody));
    g.setColour(silent ? theme::text : theme::muted);
    g.drawText(silent ? "No sound is coming in. Check your microphone." : "Say your beat, then stop.",
               area.withHeight(28).withY(mid - half - 44), juce::Justification::centredRight, false);

    // Newest at the right, scrolling left.
    constexpr float step = 4;
    const int bars = std::min(static_cast<int>(kHistory), static_cast<int>(area.getWidth() / step));
    g.setColour(theme::faint);
    g.fillRect(area.getX(), mid - 0.5f, area.getWidth(), 1.0f);
    g.setColour(theme::text.withAlpha(0.85f));
    for (int i = 0; i < bars; ++i) {
        const float v = history[(historyAt + kHistory - 1 - static_cast<size_t>(i)) % kHistory];
        if (v <= 0)
            continue;
        const float h = std::max(1.5f, v * half);
        g.fillRoundedRectangle(area.getRight() - step * static_cast<float>(i + 1) + 1, mid - h, step - 1.5f, 2 * h,
                               1.2f);
    }
}

void Stage::paintAnalysing(juce::Graphics& g) {
    const auto area = getLocalBounds().toFloat().withTrimmedLeft(kInset);
    const float rowH = 28;
    const float top = area.getCentreY() - (3 * rowH + 2 * kGroupGap) / 2;
    const float phase = static_cast<float>(std::fmod(nowMs() / 1100.0, 1.0));
    const float sweep = area.getX() - 200 + phase * (area.getWidth() + 400);
    for (int i = 0; i < 3; ++i) {
        const juce::Rectangle<float> row(area.getX(), top + static_cast<float>(i) * (rowH + kGroupGap), area.getWidth(),
                                         rowH);
        g.setColour(theme::text.withAlpha(0.035f));
        g.fillRoundedRectangle(row, 7);
        juce::ColourGradient shine(theme::text.withAlpha(0.0f), sweep - 160, 0, theme::text.withAlpha(0.0f),
                                   sweep + 160, 0, false);
        shine.addColour(0.5, theme::text.withAlpha(0.09f));
        g.setGradientFill(shine);
        g.fillRoundedRectangle(row, 7);
    }
    g.setColour(theme::muted);
    g.setFont(theme::font(theme::kBody));
    g.drawText("Finding your beat", area.withHeight(24).withY(top - 40), juce::Justification::centred, false);
}

void Stage::paintLanes(juce::Graphics& g) {
    if (!snapshot)
        return;
    const auto& pattern = snapshot->pattern;
    if (lanes.empty()) {
        g.setColour(theme::muted);
        g.setFont(theme::font(theme::kBody));
        g.drawText("No beat in that one. Try again, a little louder.", getLocalBounds(), juce::Justification::centred,
                   false);
        return;
    }

    const auto clip = g.getClipBounds().toFloat();
    const auto gx = static_cast<float>(gridX());
    const auto gw = static_cast<float>(getWidth()) - gx;
    const int beats = pattern.bars * 4;
    const float perBeat = gw / static_cast<float>(beats);
    const float top = rows.front().y;
    const float bottom = rows.back().y + rows.back().height;

    for (size_t i = 0; i < lanes.size(); ++i) {
        g.setColour(theme::text.withAlpha(0.035f));
        g.fillRoundedRectangle(gx, rows[i].y, gw, rows[i].height, std::min(7.0f, rows[i].height / 2));
        if (lanes[i].implied()) {
            // Added by the dial, not sung: a lighter label without controls.
            g.setColour(theme::drumColour(lanes[i].drum).withAlpha(0.5f));
            g.setFont(theme::font(theme::kBody));
            g.drawText(theme::drumName(lanes[i].drum), juce::Rectangle<float>(8, rows[i].y, gx - 48, rows[i].height),
                       juce::Justification::centredLeft, false);
        }
    }
    for (int b = 1; b < beats; ++b) {
        const float x = gx + perBeat * static_cast<float>(b);
        if (x < clip.getX() - 1 || x > clip.getRight() + 1)
            continue;
        g.setColour(theme::text.withAlpha(b % 4 == 0 ? 0.11f : 0.04f));
        g.fillRect(x - 0.5f, top, 1.0f, bottom - top);
    }

    const double loop = beats;
    const double pulseBeats = kPulseSeconds * pattern.bpm / 60;
    const float mark = juce::jlimit(3.0f, 13.0f, perBeat / 4 * 0.6f);
    for (size_t i = 0; i < lanes.size(); ++i) {
        const auto& lane = lanes[i];
        const float rowH = rows[i].height;
        const float cy = rows[i].y + rowH / 2;
        const float dim = lane.implied() ? 0.4f : 1.0f;

        // A roll reads as one gesture: its notes sit on a shared bar.
        for (size_t a = 0; a < lane.notes.size();) {
            const Note& first = pattern.notes[static_cast<size_t>(lane.notes[a])];
            size_t b = a + 1;
            while (b < lane.notes.size() && first.gesture >= 0
                   && pattern.notes[static_cast<size_t>(lane.notes[b])].gesture == first.gesture)
                ++b;
            if (b - a > 1) {
                const float x0 = beatX(first.beat);
                const float x1 = beatX(pattern.notes[static_cast<size_t>(lane.notes[b - 1])].beat) + mark * 0.6f;
                g.setColour(theme::drumColour(first.drum).withAlpha(0.2f * dim));
                g.fillRoundedRectangle(x0 - 2, cy - rowH * 0.2f, x1 - x0 + 4, rowH * 0.4f, rowH * 0.2f);
            }
            a = b;
        }

        for (size_t k = 0; k < lane.notes.size(); ++k) {
            const Note& n = pattern.notes[static_cast<size_t>(lane.notes[k])];
            const bool inRoll =
                n.gesture >= 0
                && ((k > 0 && pattern.notes[static_cast<size_t>(lane.notes[k - 1])].gesture == n.gesture)
                    || (k + 1 < lane.notes.size()
                        && pattern.notes[static_cast<size_t>(lane.notes[k + 1])].gesture == n.gesture));
            const float x = beatX(n.beat);
            const float tail = static_cast<float>(n.length) * perBeat;
            if (x - 12 > clip.getRight() || x + std::max(tail, mark) + 12 < clip.getX())
                continue;
            const float v = static_cast<float>(n.velocity) / 127.0f;
            float pulse = 0;
            if (playhead >= 0) {
                const double age = std::fmod(playhead - n.beat + loop, loop);
                if (age < pulseBeats)
                    pulse = static_cast<float>(1 - age / pulseBeats);
            }
            pulse *= pulse;
            const auto c = theme::drumColour(n.drum);
            const float w = inRoll ? mark * 0.6f : mark;
            const float h = rowH * (0.4f + 0.48f * v) * (1 + 0.18f * pulse);
            if (n.length >= 0.5) { // only sustained sounds (open hat, crash) show their length
                g.setColour(c.withAlpha(0.22f * dim));
                g.fillRoundedRectangle(x, cy - 2, tail, 4, 2);
            }
            const juce::Rectangle<float> r(x, cy - h / 2, w, h);
            if (pulse > 0) {
                g.setColour(c.withAlpha(0.32f * pulse * dim));
                g.fillRoundedRectangle(r.expanded(2 + 5 * pulse), std::min(w, h) / 2 + 4);
            }
            g.setColour(c.withAlpha(std::min(1.0f, (0.45f + 0.55f * v + 0.4f * pulse) * dim)));
            g.fillRoundedRectangle(r, std::min(w, h) / 2);
        }
    }

    if (playhead >= 0) {
        const float x = beatX(playhead);
        g.setColour(theme::text.withAlpha(0.45f));
        g.fillRoundedRectangle(x - 0.75f, top - 4, 1.5f, bottom - top + 8, 0.75f);
    }
}

}
