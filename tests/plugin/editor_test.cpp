#include "plugin/support/editor_probe.h"
#include "plugin/support/harness.h"

#include "processor/parameters.h"
#include "support/signals.h"
#include "ui/lanes.h"

#include <beatbox/engine.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <thread>

using namespace beatbox;
using test::EditorProbe;
using test::PluginHarness;
using test::waitFor;
using State = Session::State;
using Mode = Stage::Mode;

namespace {

// Two bars at 96 bpm sung as kick, snare, a crash, a roll and two toms, and no hats: the Produced end adds them.
std::vector<float> beatTake(double rate) {
    constexpr double step = 60.0 / 96 / 4;
    constexpr double start = 0.4;
    const auto kick = test::thump(0.16, rate);
    const auto snare = test::noiseBurst(1800, 0.12, 3, rate);
    const auto crash = test::noiseBurst(6000, 0.6, 5, rate);
    const auto roll = test::trill(28, 0.3, 190, 0.95f, rate);
    const auto tomHigh = test::vowel(240, 0.16, rate);
    const auto tomLow = test::vowel(120, 0.2, rate);
    test::TakeBuilder b(start + 32 * step + 0.8, rate);
    b.noiseFloor(-62);
    const auto at = [&](int s) { return start + s * step; };
    b.add(at(0), crash, -3);
    for (int bar = 0; bar < 2; ++bar) {
        const int o = bar * 16;
        b.add(at(o), kick);
        b.add(at(o + 4), snare, -1);
        b.add(at(o + 8), kick, -2);
    }
    b.add(at(10), kick, -5);
    b.add(at(12), snare, -1);
    b.add(at(14), snare, -12);
    b.add(at(16 + 7), kick, -8);
    b.add(at(16 + 10), roll, -4);
    b.add(at(16 + 13), tomHigh, -2);
    b.add(at(16 + 14), tomHigh, -4);
    b.add(at(16 + 15), tomLow, -2);
    return b.samples();
}

juce::Image render(juce::Component& c, float scale) {
    return c.createComponentSnapshot(c.getLocalBounds(), true, scale);
}

void save(juce::Component& c, const juce::File& dir, const juce::String& name) {
    for (const float scale : {1.0f, 2.0f}) {
        const auto image = render(c, scale);
        const auto file = dir.getChildFile(name + (scale > 1 ? "@2x.png" : ".png"));
        file.deleteFile();
        juce::FileOutputStream out(file);
        REQUIRE(out.openedOk());
        REQUIRE(juce::PNGImageFormat().writeImageToStream(image, out));
    }
}

// Plays the loop a little and runs the frames the timer would.
void playFrames(PluginHarness& h, EditorProbe& probe, double seconds) {
    const int blocks = static_cast<int>(seconds * h.sampleRate() / PluginHarness::kBlock);
    for (int i = 0; i < blocks; ++i) {
        h.playSilence(static_cast<double>(PluginHarness::kBlock) / h.sampleRate());
        probe.frame();
    }
}

void setDial(PluginHarness& h, EditorProbe& probe, float value) {
    const auto before = h.session().snapshot()->revision;
    h.setParameter(param::dial, value);
    REQUIRE(waitFor([&] {
        const auto s = h.session().snapshot();
        return s->revision != before && juce::exactlyEqual(s->settings.dial, value);
    }));
    probe.refresh();
}

}

TEST_CASE("lanes are ordered by drum, a drum's voices before its implied notes") {
    Pattern p;
    p.voiceDrums = {Drum::Snare, Drum::Kick, Drum::ClosedHat, Drum::Kick};
    p.notes = {{.beat = 0, .drum = Drum::Kick, .voice = 1},         {.beat = 0, .drum = Drum::ClosedHat, .voice = -1},
               {.beat = 0.5, .drum = Drum::Kick, .voice = 3},       {.beat = 1, .drum = Drum::Snare, .voice = 0},
               {.beat = 1.5, .drum = Drum::ClosedHat, .voice = -1}, {.beat = 2, .drum = Drum::Kick, .voice = -1}};
    const auto lanes = lanesOf(p);
    REQUIRE(lanes.size() == 6);
    const std::pair<Drum, int> expected[] = {{Drum::Kick, 1},  {Drum::Kick, 3},      {Drum::Kick, -1},
                                             {Drum::Snare, 0}, {Drum::ClosedHat, 2}, {Drum::ClosedHat, -1}};
    for (size_t i = 0; i < lanes.size(); ++i) {
        CHECK(lanes[i].drum == expected[i].first);
        CHECK(lanes[i].voice == expected[i].second);
    }
    CHECK(lanes[0].notes == std::vector<int>{0});
    CHECK(lanes[4].notes.empty()); // a voice without notes still has its lane
    CHECK(lanes[5].notes == std::vector<int>{1, 4});
}

TEST_CASE("the editor follows the session from Empty through Recording to Ready") {
    PluginHarness h;
    Editor editor(h.processor());
    EditorProbe probe(editor);
    CHECK(probe.stage().mode() == Mode::Empty);
    CHECK_FALSE(probe.dial().isVisible());
    CHECK_FALSE(probe.animating());

    probe.record().onClick();
    CHECK(h.session().state() == State::Recording);
    CHECK(probe.stage().mode() == Mode::Recording);
    CHECK(probe.record().getTitle() == "Stop");
    CHECK(probe.animating());
    h.play(test::clearTake(h.sampleRate()));
    probe.record().onClick();
    h.playSilence(0.02);
    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
    probe.refresh();
    CHECK(probe.stage().mode() == Mode::Ready);
    CHECK(probe.record().getTitle() == "Record");
    CHECK(probe.dial().isVisible());
    CHECK(probe.midi().isVisible());
    CHECK(probe.loop().getToggleState()); // a new take loops by itself
    CHECK(probe.laneNames().size() == h.session().snapshot()->pattern.voiceDrums.size());
    CHECK(probe.auditions().size() == probe.laneNames().size());
    CHECK(h.allocations() == 0);
}

TEST_CASE("the editor animates only while something moves") {
    PluginHarness h;
    Editor editor(h.processor());
    EditorProbe probe(editor);
    h.record(test::clearTake(h.sampleRate()));
    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
    probe.refresh();
    playFrames(h, probe, 0.1);
    CHECK(probe.animating());
    probe.loop().onClick();
    CHECK_FALSE(h.session().isLooping());
    playFrames(h, probe, 0.05);
    CHECK_FALSE(probe.animating());
}

TEST_CASE("controls change the session: tempo, lane drum, audition") {
    PluginHarness h;
    h.setParameter(param::preview, 0);
    Editor editor(h.processor());
    EditorProbe probe(editor);
    h.record(test::clearTake(h.sampleRate()));
    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
    probe.refresh();

    probe.half().onClick();
    REQUIRE(waitFor([&] { return h.session().snapshot()->settings.tempoShift == -1; }));
    probe.refresh();
    CHECK(probe.half().getToggleState());
    probe.half().onClick();
    REQUIRE(waitFor([&] { return h.session().snapshot()->settings.tempoShift == 0; }));

    const auto names = probe.laneNames();
    REQUIRE_FALSE(names.empty());
    names.front()->onClick();
    REQUIRE(probe.popover().isOpen());
    auto* picker = probe.popover().contentComponent();
    juce::Button* crash = nullptr;
    for (auto* c : picker->getChildren())
        if (c->getTitle() == "Crash")
            crash = dynamic_cast<juce::Button*>(c);
    REQUIRE(crash != nullptr);
    crash->onClick();
    CHECK_FALSE(probe.popover().isOpen());
    REQUIRE(waitFor([&] {
        const auto& drums = h.session().snapshot()->pattern.voiceDrums;
        return std::find(drums.begin(), drums.end(), Drum::Crash) != drums.end();
    }));

    h.session().setLooping(false);
    h.playSilence(0.2);
    probe.auditions().front()->onClick();
    const auto out = h.playSilence(0.3);
    CHECK(std::any_of(out.begin(), out.end(), [](float s) { return std::abs(s) > 0.05f; }));
}

TEST_CASE("a dropped audio file is imported; other files are refused") {
    PluginHarness h;
    Editor editor(h.processor());
    EditorProbe probe(editor);
    const auto dir = juce::File::createTempFile("beatbox-drop");
    REQUIRE(dir.createDirectory());
    const auto wav = dir.getChildFile("take.wav");
    {
        const auto take = test::clearTake(48000);
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream>(wav);
        auto writer = juce::WavAudioFormat().createWriterFor(
            stream, juce::AudioFormatWriterOptions{}.withSampleRate(48000).withNumChannels(1).withBitsPerSample(24));
        REQUIRE(writer != nullptr);
        const float* channels[] = {take.data()};
        REQUIRE(writer->writeFromFloatArrays(channels, 1, static_cast<int>(take.size())));
    }
    CHECK_FALSE(editor.isInterestedInFileDrag({dir.getChildFile("notes.txt").getFullPathName()}));
    CHECK_FALSE(editor.isInterestedInFileDrag({wav.getFullPathName(), wav.getFullPathName()}));
    REQUIRE(editor.isInterestedInFileDrag({wav.getFullPathName()}));
    editor.filesDropped({wav.getFullPathName()}, 10, 10);
    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
    probe.refresh();
    CHECK(probe.stage().mode() == Mode::Ready);
    dir.deleteRecursively();
}

TEST_CASE("Space toggles recording in the Standalone only") {
    {
        PluginHarness h;
        Editor editor(h.processor());
        CHECK_FALSE(editor.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)));
        CHECK(h.session().state() == State::Empty);
    }
    juce::AudioProcessor::setTypeOfNextNewPlugin(juce::AudioProcessor::wrapperType_Standalone);
    PluginHarness h;
    juce::AudioProcessor::setTypeOfNextNewPlugin(juce::AudioProcessor::wrapperType_Undefined);
    Editor editor(h.processor());
    CHECK(editor.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)));
    CHECK(h.session().state() == State::Recording);
    h.playSilence(0.05);
    CHECK(editor.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)));
    h.playSilence(0.05);
    REQUIRE(waitFor([&] { return h.session().state() != State::Recording; }));
}

TEST_CASE("the Standalone hears the input but does not pass it to the speakers") {
    juce::AudioProcessor::setTypeOfNextNewPlugin(juce::AudioProcessor::wrapperType_Standalone);
    PluginHarness h;
    juce::AudioProcessor::setTypeOfNextNewPlugin(juce::AudioProcessor::wrapperType_Undefined);
    h.setParameter(param::preview, 0);
    const auto take = test::clearTake(h.sampleRate());
    h.session().startRecording();
    const auto out = h.play(take);
    CHECK(std::all_of(out.begin(), out.end(), [](float s) { return s == 0.0f; }));
    h.session().stopRecording();
    h.playSilence(0.02);
    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
    CHECK(h.session().snapshot()->take->samples == take);
    CHECK(h.allocations() == 0);
}

TEST_CASE("recording with no input says so") {
    PluginHarness h;
    Editor editor(h.processor());
    EditorProbe probe(editor);
    probe.record().onClick();
    const auto until = juce::Time::getMillisecondCounterHiRes() + 1800;
    while (juce::Time::getMillisecondCounterHiRes() < until) {
        h.playSilence(0.01);
        probe.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(probe.stage().noInput());
    probe.record().onClick();
}

TEST_CASE("a state restore right after the editor opens shows the restored take") {
    juce::MemoryBlock state;
    {
        PluginHarness source;
        source.record(test::clearTake(source.sampleRate()));
        REQUIRE(waitFor([&] { return source.session().state() == State::Ready; }));
        source.processor().getStateInformation(state);
    }
    PluginHarness h;
    Editor editor(h.processor());
    EditorProbe probe(editor);
    h.processor().setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    probe.refresh();
    CHECK(probe.stage().mode() == Mode::Analysing);
    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
    probe.refresh();
    CHECK(probe.stage().mode() == Mode::Ready);
    CHECK_FALSE(probe.laneNames().empty());

    h.processor().setStateInformation(nullptr, 0); // and back to nothing
    REQUIRE(waitFor([&] { return h.session().state() == State::Empty; }));
    probe.refresh();
    CHECK(probe.stage().mode() == Mode::Empty);
    CHECK(probe.laneNames().empty());
    CHECK_FALSE(probe.dial().isVisible());
}

TEST_CASE("the editor closes and reopens while the loop plays") {
    PluginHarness h;
    h.record(test::clearTake(h.sampleRate()));
    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
    for (int i = 0; i < 5; ++i) {
        auto editor = std::make_unique<Editor>(h.processor());
        EditorProbe probe(*editor);
        playFrames(h, probe, 0.05);
        CHECK(probe.stage().mode() == Mode::Ready);
        editor.reset();
        h.playSilence(0.05);
    }
    CHECK(h.allocations() == 0);
}

// Renders every state at 1x and 2x into $BEATBOX_SCREENSHOTS (default: ./screenshots). Hidden: run it by its tag.
TEST_CASE("editor screenshots", "[.screenshots]") {
    const auto dir = juce::File::getCurrentWorkingDirectory().getChildFile(
        juce::SystemStats::getEnvironmentVariable("BEATBOX_SCREENSHOTS", "screenshots"));
    REQUIRE(dir.createDirectory());

    // Holds the analysis at a gate, to catch the Analysing state.
    struct GatedSegmenter final : Segmenter {
        std::vector<Gesture> segment(std::span<const float> audio) const override {
            gate.wait();
            return inner->segment(audio);
        }
        std::shared_ptr<const Segmenter> inner = makeSegmenter();
        mutable juce::WaitableEvent gate{true};
    };
    auto segmenter = std::make_shared<GatedSegmenter>();
    PluginHarness h(48000, Engine(Stages{.segmenter = segmenter}));
    auto editor = std::make_unique<Editor>(h.processor());
    EditorProbe probe(*editor);
    save(*editor, dir, "empty");

    const auto take = beatTake(h.sampleRate());
    probe.record().onClick();
    const size_t until = take.size() * 3 / 4; // stop mid-take: the waveform is still running
    for (size_t at = 0; at < until; at += PluginHarness::kBlock) {
        h.play(std::span(take).subspan(at, std::min<size_t>(PluginHarness::kBlock, until - at)));
        probe.frame();
    }
    save(*editor, dir, "recording");
    h.play(std::span(take).subspan(until));
    probe.record().onClick();
    h.playSilence(0.02);
    REQUIRE(waitFor([&] { return h.session().state() == State::Analysing; }));
    probe.refresh();
    probe.frame();
    save(*editor, dir, "analysing");
    segmenter->gate.signal();
    REQUIRE(waitFor([&] { return h.session().state() == State::Ready; }));
    // A real voice reads better than the synthetic take, where there is one: BEATBOX_SCREENSHOT_TAKE, an audio file.
    if (const auto real = juce::SystemStats::getEnvironmentVariable("BEATBOX_SCREENSHOT_TAKE", {}); real.isNotEmpty()) {
        const auto before = h.session().snapshot()->analysis;
        h.session().importFile(juce::File::getCurrentWorkingDirectory().getChildFile(real));
        REQUIRE(
            waitFor([&] { return h.session().state() == State::Ready && h.session().snapshot()->analysis != before; }));
    }
    probe.refresh();

    for (const auto& [value, name] : {std::pair{0.0f, "ready-literal"}, {0.5f, "ready"}, {1.0f, "ready-produced"}}) {
        setDial(h, probe, value);
        playFrames(h, probe, 1.0);
        save(*editor, dir, name);
    }
    setDial(h, probe, 0.5f);
    playFrames(h, probe, 0.3);

    probe.laneNames().front()->onClick();
    save(*editor, dir, "lane-menu");
    probe.popover().close();
    probe.openSettings();
    save(*editor, dir, "settings");
    for (auto* c : probe.popover().contentComponent()->getChildren())
        if (auto* b = dynamic_cast<juce::Button*>(c); b != nullptr && b->getTitle() == "Forget my sounds")
            b->onClick();
    save(*editor, dir, "forget");
    probe.popover().close();
    probe.setDropHover(true);
    save(*editor, dir, "drop");
    probe.setDropHover(false);

    editor->setSize(Editor::kMinWidth, Editor::kMinHeight);
    save(*editor, dir, "minimum");
    editor->setSize(1200, 700);
    save(*editor, dir, "large");
}
