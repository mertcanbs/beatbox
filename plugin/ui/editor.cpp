#include "ui/editor.h"

#include "processor/parameters.h"
#include "ui/icons.h"

#include <algorithm>

namespace beatbox {

namespace {

constexpr int kMargin = 24;
constexpr int kTop = 18;
constexpr int kBar = 44;
constexpr int kControl = 34; // height of the smaller top-bar controls
constexpr int kDialThumb = 10;
constexpr int kFrameRate = 60;

const juce::String kDot = juce::String::fromUTF8(" \xc2\xb7 ");

bool isAudioFile(const juce::String& path) {
    return juce::File(path).hasFileExtension("wav;wave;aif;aiff;aifc;flac;ogg;mp3;m4a;caf");
}

}

Editor::Editor(Processor& p)
    : AudioProcessorEditor(p), session(p.session()), parameters(p.parameters()),
      standalone(p.wrapperType == juce::AudioProcessor::wrapperType_Standalone), loop("Loop", icons::play, "Loop"),
      half("Half time", nullptr, juce::String::fromUTF8("\xc2\xbd\xc3\x97")),
      twice("Double time", nullptr, juce::String::fromUTF8("2\xc3\x97")),
      midi([this] { return session.exportMidiFile(); }), menu("More", icons::dots),
      dialAttachment(parameters, param::dial.getParamID(), dial) {
    setLookAndFeel(&look);
    setTitle("Beatbox");
    setOpaque(true);

    record.onClick = [this] { toggleRecording(); };
    addAndMakeVisible(record);

    loop.setTooltip("Play or pause the loop");
    loop.onClick = [this] {
        session.setLooping(!session.isLooping());
        refresh();
    };
    half.setTooltip("Half time");
    half.onClick = [this] { session.setTempoShift(shown && shown->settings.tempoShift == -1 ? 0 : -1); };
    twice.setTooltip("Double time");
    twice.onClick = [this] { session.setTempoShift(shown && shown->settings.tempoShift == 1 ? 0 : 1); };
    menu.setTooltip("Settings");
    menu.setColour(theme::muted);
    menu.onClick = [this] { showSettings(); };
    for (juce::Component* c : {static_cast<juce::Component*>(&loop), static_cast<juce::Component*>(&half),
                               static_cast<juce::Component*>(&twice), static_cast<juce::Component*>(&midi)})
        addChildComponent(c);
    addAndMakeVisible(menu);

    stage.onPickDrum = [this](int voice, Drum drum, juce::Rectangle<int> anchor) {
        showDrumPicker(voice, drum, anchor + stage.getPosition());
    };
    stage.onAudition = [this](int voice) { session.auditionVoice(voice); };
    addAndMakeVisible(stage);

    dial.setSliderStyle(juce::Slider::LinearHorizontal);
    dial.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    dial.setTitle("Literal to produced");
    dial.setTooltip("Literal: as you said it. Produced: as a drummer would play it.");
    dial.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    dial.setDoubleClickReturnValue(true, 0.5);
    dial.getProperties().set(theme::kCentreTick, true);
    dial.onValueChange = [this] { repaint(dialLabelArea()); };
    addChildComponent(dial);

    addChildComponent(popover);

    if (standalone)
        setWantsKeyboardFocus(true);

    setResizable(true, true);
    setResizeLimits(kMinWidth, kMinHeight, 1600, 1000);
    setSize(kWidth, kHeight);

    session.addChangeListener(this);
    refresh();
}

Editor::~Editor() {
    session.removeChangeListener(this);
    setLookAndFeel(nullptr);
}

void Editor::refresh() {
    const auto state = session.state();
    auto snap = session.snapshot();
    if (snap != shown) {
        if (popover.isOpen() && !pickerFor.expired() && (!snap || pickerFor.lock() != snap->analysis))
            popover.close();
        shown = snap;
        stage.setSnapshot(snap);
        if (snap) {
            const int bars = snap->pattern.bars;
            tempoText = juce::String(juce::roundToInt(snap->pattern.bpm)) + " bpm" + kDot + juce::String(bars)
                        + (bars == 1 ? " bar" : " bars");
            half.setToggleState(snap->settings.tempoShift == -1, juce::dontSendNotification);
            twice.setToggleState(snap->settings.tempoShift == 1, juce::dontSendNotification);
        }
        repaint(tempoArea);
    }

    const auto mode = state == Session::State::Recording       ? Stage::Mode::Recording
                      : state == Session::State::Analysing     ? Stage::Mode::Analysing
                      : state == Session::State::Ready && snap ? Stage::Mode::Ready
                                                               : Stage::Mode::Empty;
    stage.setMode(mode);
    record.setRecording(state == Session::State::Recording);
    record.setEnabled(state != Session::State::Analysing);

    const bool nowReady = mode == Stage::Mode::Ready;
    if (nowReady != ready) {
        ready = nowReady;
        for (juce::Component* c : {static_cast<juce::Component*>(&loop), static_cast<juce::Component*>(&half),
                                   static_cast<juce::Component*>(&twice), static_cast<juce::Component*>(&midi),
                                   static_cast<juce::Component*>(&dial)})
            c->setVisible(ready);
        if (!ready && !pickerFor.expired())
            popover.close();
        repaint();
    }
    const bool looping = session.isLooping();
    loop.setToggleState(looping, juce::dontSendNotification);
    loop.setIcon(looping ? icons::pause : icons::play);

    // Not restarted when running: change messages while the dial moves would keep pushing the next frame back.
    if ((mode == Stage::Mode::Recording || mode == Stage::Mode::Analysing || (ready && looping)) && !isTimerRunning())
        startTimerHz(kFrameRate);
}

void Editor::timerCallback() {
    const bool recording = session.state() == Session::State::Recording;
    const float peak = session.inputLevel();
    record.setLevel(recording ? peak : 0);
    const bool looping = session.isLooping();
    if (looping != loop.getToggleState())
        refresh();
    if (!stage.tick(session.playhead(), peak, session.recordedSeconds()) && !recording)
        stopTimer();
}

void Editor::toggleRecording() {
    popover.close();
    if (session.state() == Session::State::Recording)
        session.stopRecording();
    else
        session.startRecording();
    refresh();
}

void Editor::showDrumPicker(int voice, Drum current, juce::Rectangle<int> anchor) {
    if (!shown)
        return;
    pickerFor = shown->analysis;
    popover.setBounds(getLocalBounds());
    popover.show(std::make_unique<DrumPicker>(current,
                                              [this, voice](Drum drum) {
                                                  if (const auto snap = session.snapshot();
                                                      snap && snap->analysis == pickerFor.lock())
                                                      session.setVoiceDrum(voice, drum);
                                                  popover.close();
                                              }),
                 anchor.withTrimmedLeft(4));
}

void Editor::showSettings() {
    pickerFor.reset();
    popover.setBounds(getLocalBounds());
    auto content = std::make_unique<SettingsPanel>(parameters, [this] {
        session.forgetProfile();
        popover.close();
    });
    const auto at = menu.getBounds();
    const int width = content->getWidth();
    popover.show(std::move(content), at.withX(at.getRight() - width));
}

juce::Rectangle<int> Editor::dialLabelArea() const { return {dial.getX(), dial.getBottom() - 2, dial.getWidth(), 22}; }

void Editor::paint(juce::Graphics& g) {
    g.fillAll(theme::background);
    if (!ready)
        return;
    g.setFont(theme::font(theme::kBody));
    g.setColour(theme::muted);
    g.drawText(tempoText, tempoArea, juce::Justification::centredRight, false);

    // The end nearer the dial's setting reads brighter.
    const auto value = static_cast<float>(dial.getValue());
    const auto labels = dialLabelArea().reduced(kDialThumb, 0);
    g.setFont(theme::font(theme::kSmall));
    g.setColour(theme::muted.interpolatedWith(theme::text, 1 - value));
    g.drawText("Literal", labels, juce::Justification::centredLeft, false);
    g.setColour(theme::muted.interpolatedWith(theme::text, value));
    g.drawText("Produced", labels, juce::Justification::centredRight, false);
}

void Editor::paintOverChildren(juce::Graphics& g) {
    if (!dropHover)
        return;
    const auto area = getLocalBounds().toFloat().reduced(8);
    g.setColour(theme::background.withAlpha(0.82f));
    g.fillRoundedRectangle(area, 14);
    g.setColour(theme::text.withAlpha(0.5f));
    g.drawRoundedRectangle(area, 14, 2);
    g.setColour(theme::text);
    g.setFont(theme::font(theme::kLarge, true));
    g.drawText("Drop to turn it into drums", area, juce::Justification::centred, false);
}

void Editor::resized() {
    const int w = getWidth();
    const int h = getHeight();
    constexpr int barMid = kTop + kBar / 2;
    const auto centred = [](int x, int width, int height) {
        return juce::Rectangle<int>(x, barMid - height / 2, width, height);
    };

    record.setBounds(kMargin - 4, kTop, record.preferredWidth(kBar), kBar);
    loop.setBounds(centred(record.getRight() + 14, loop.preferredWidth(kControl), kControl));

    menu.setBounds(centred(w - kMargin - kControl + 6, kControl, kControl));
    midi.setBounds(centred(menu.getX() - 8 - midi.preferredWidth(), midi.preferredWidth(), kControl));
    const int pill = std::max(half.preferredWidth(28), twice.preferredWidth(28)) - 6;
    twice.setBounds(centred(midi.getX() - 20 - pill, pill, 28));
    half.setBounds(centred(twice.getX() - 2 - pill, pill, 28));
    tempoArea = centred(loop.getRight() + 12, half.getX() - 10 - (loop.getRight() + 12), kBar);

    const int stageTop = kTop + kBar + 20;
    const int dialTop = h - 60;
    stage.setBounds(kMargin - Stage::kInset, stageTop, w - 2 * kMargin + Stage::kInset, dialTop - 16 - stageTop);

    const int gridLeft = stage.getX() + stage.gridX();
    dial.setBounds(gridLeft - kDialThumb, dialTop, w - kMargin - gridLeft + 2 * kDialThumb, 28);
    popover.setBounds(getLocalBounds());
}

bool Editor::keyPressed(const juce::KeyPress& key) {
    if (standalone && key == juce::KeyPress::spaceKey) {
        toggleRecording();
        return true;
    }
    return false;
}

void Editor::visibilityChanged() {
    if (standalone && isShowing())
        grabKeyboardFocus();
}

bool Editor::isInterestedInFileDrag(const juce::StringArray& files) {
    const auto s = session.state();
    return files.size() == 1 && isAudioFile(files[0]) && (s == Session::State::Empty || s == Session::State::Ready);
}

void Editor::fileDragEnter(const juce::StringArray&, int, int) {
    dropHover = true;
    repaint();
}

void Editor::fileDragExit(const juce::StringArray&) {
    dropHover = false;
    repaint();
}

void Editor::filesDropped(const juce::StringArray& files, int, int) {
    dropHover = false;
    popover.close();
    session.importFile(juce::File(files[0]));
    refresh();
    repaint();
}

}
