# Beatbox — design

Voice sketch in, drum MIDI out. Vocalise the beat in your head, get a drum pattern you can drag onto any drum instrument.

## Principles

- **One job.** Voice → drum pattern. No mixer, no sample browser, no piano roll.
- **One shot.** Record, stop, usable result. No setup, no calibration.
- **Any vocabulary.** Not for beatboxers. "bom", "ta", "tu", "trrra", "tsack" all work; there is no fixed sound → drum table.
- **Correct once.** A fix applies to the whole take and is remembered for the next one.
- **MIDI is the product.** Sounds belong to the user's own drum instrument.

## Experience

```
┌────────────────────────────────────────────────────┐
│  ● Record     ▶ Loop      92 bpm · 2 bars   ⇣ MIDI │
│                                                    │
│  Kick   ▸  ■ · · · ■ · ■ · · · · · ■ · · ·         │
│  Snare  ▸  · · · · ■ · · · · · · · ■ · ≋ ≋         │
│  Tom    ▸  · · · · · · · · · · · · · · · ·  ■ ■    │
│                                                    │
│  Literal ─────────────●───────────── Produced      │
└────────────────────────────────────────────────────┘
```

1. Record (or drop an audio file on the window). Vocalise. Stop.
2. The pattern appears and loops. Each lane is one *voice*: a group of sounds the user made alike.
3. The dial re-renders instantly, from exactly-what-you-did to what-a-drummer-would-play.
4. Wrong drum? Click the lane name, pick another. `▸` plays the user's own sound for that lane.
5. Drag `⇣ MIDI` onto an instrument track.

Everything else is inferred: tempo, bar count, number of drums. The only extra control is a ½× / 2× tempo toggle, since tempo octave is ambiguous.

## Engine

Interpretation, not classification. Three kinds of evidence are decoded together:

- **Sound shape** — continuous descriptors per sound, never a class label.
- **Contrast inside the take** — the user's vocabulary in this phrase: which sounds are alike, which is darker, which is lower.
- **Musical context** — where a voice sits in the bar and phrase, scored against statistics of real drum patterns.

| Stage | In → out | Responsibility |
|---|---|---|
| Segmenter | audio → gestures | Find each vocal sound: onset, end, loudness, trill pulses. |
| Describer | gesture → descriptor | Brightness, noisiness, pitch, attack, decay, low-band energy, trill rate. |
| Grouper | descriptors → voices | Cluster alike gestures; the number of voices is inferred. |
| Rhythm | onsets → grid | Tempo, downbeat, bar count, straight / swing / triplet. Uses host tempo when the transport is running. |
| Interpreter | voices + grid + profile + prior → assignment | Choose the voice → drum mapping that best explains all evidence. |
| Arranger | gestures + assignment + grid + dial → pattern | Emit notes: quantise, velocities, rolls, flams, implied layers. |

A gesture is not a hit. A rolled "trrra" becomes a roll landing on an accent; a long "tshhh" becomes an open hat or crash with length. Toms are ordered by relative pitch.

The interpreter scores every candidate assignment:

```
score = acoustic fit + profile match + w(dial) · context prior
```

Context alone identifies about half of real drum parts, so it breaks ties; clear sound evidence wins, and a sound the user has taught decides its voice. Several voices may share a drum.

Two entry points keep the UI instant:

- `analyze(take) → Analysis` — segment, describe, group, rhythm. Once per take, on a worker thread.
- `arrange(analysis, dial, overrides, profile) → Pattern` — interpret and arrange. Cheap; runs on every dial move or lane reassignment.

### The dial

| Position | Timing | Notes | Assignment |
|---|---|---|---|
| Literal | As performed | One note per sound, performed dynamics | Voice and profile lead; context breaks ties |
| Middle | Snapped to grid | Double triggers removed, dynamics evened | Context prior weighs in |
| Produced | Snapped, loop trimmed to whole bars | Implied layers added (steady hats under kick and snare), fills tidied, ghost notes | Context prior dominates |

### Profile

Every lane reassignment stores the voice's descriptor with the chosen drum in a local profile (per-user app data, shared by all instances). Dragging the MIDI out counts as quiet approval of the lanes left untouched. The interpreter treats the profile as evidence, so later takes start from the user's own vocabulary. One menu item forgets it.

The profile file is the single source of truth: every change is one locked read-modify-write, so instances never hold private learning and never merge.

- **Where**: `profile.json` in `Beatbox` under the per-user application data folder (`~/Library/Application Support` on macOS, `%APPDATA%` on Windows). Written to a temporary file and renamed into place, so a crash mid-write leaves the old one. Missing, unreadable or corrupt reads as empty, and is replaced only by the next lesson.
- **Last word wins, once**: a take teaches at most one lesson per voice: the user's reassignment (weight 1), else the drum its lane showed at the last MIDI drag (0.25). A changed lesson takes back the one it replaces (`Profile::unlearn`), so reassigning twice or dragging five times teaches once. Lessons are written by the worker as they happen.
- **When it is read**: when a take is analysed, again only if the file changed on disk. That take is arranged with that profile until the next take: a lesson never moves the lanes of the take it came from, and another instance's lesson arrives with the next take.
- The core caps a profile at 256 entries and merges renditions of one sound, so it stays under ~150 kB.

### Kit

Kick, snare, rim, closed hat, open hat, high / mid / low tom, crash. Articulations: accent, ghost, flam, roll.

## Output

Notes use the General MIDI drum map, which virtually every drum instrument reads:

| Kick | Rim | Snare | Closed hat | Open hat | High tom | Mid tom | Low tom | Crash |
|---|---|---|---|---|---|---|---|---|
| 36 | 37 | 38 | 42 | 46 | 50 | 47 | 43 | 49 |

- **Drag and drop** a MIDI clip onto any track (or the desktop). Works in every host.
- **Live MIDI out** while the pattern loops, for hosts that route plugin MIDI (Live, Reaper, Bitwig, Cubase, FL). Logic does not.
- **Standalone**: virtual MIDI port plus the same drag and drop. The microphone is never passed to the speakers.

Playback starts by itself when a take is ready. It free-runs while the host is stopped and sits on the host's bars while it plays; a take recorded against a running transport stays on the bar it was recorded at. The loop switch silences both.

The plugin is an audio effect: insert it on the track that carries the mic or the recorded voice.

A small synthesised audition kit (generated in code, no sample files, can be switched off) lets the pattern be heard before it is dragged anywhere. It is a preview, not a sound source.

## State

A saved project stores the take (FLAC) and the settings, and runs the engine again on load. Each lane's drum is saved with it and pinned, so a project never changes under a profile that has learnt more since. Pins are not corrections: they are not learnt, and a pinned lane the user has not touched counts as untouched when the MIDI is dragged out. Projects saved before pins existed are interpreted with the current profile.

## Technology

- C++20, JUCE 8 (AGPLv3), CMake. Project licence: AGPL-3.0.
- Formats: VST3, AU, Standalone.
- macOS is the development and release target. Windows builds and runs tests in CI from day one; no Windows installer in v1.
- Tests: Catch2 for the core, pluginval for the plugin.

## Structure

```
core/         engine; pure C++, no JUCE
  segment/  describe/  group/  rhythm/  interpret/  arrange/  profile/  prior/  midi/
plugin/       JUCE shell
  processor/  capture, pattern playback, MIDI out, state
  worker/     runs the core off the audio thread
  ui/         editor
  preview/    audition kit
tools/
  take-recorder/   records golden-set takes
  eval/            runs the core over the golden set, prints metrics
  prior-builder/   Groove MIDI Dataset → context-prior tables
testdata/takes/    golden set
tests/
```

Boundaries:

- `core` has no JUCE, no file or device I/O, no threads. Same input, same output.
- `plugin` owns threads and I/O. The audio thread never allocates, locks, or runs analysis.
- The UI reads and writes through one narrow processor interface; it never touches the core.
- Each core stage is an interface with one implementation, so a learned model can replace a stage without touching its neighbours.

## Quality

- **Golden set**: real takes with the intended drum per sound, recorded with `tools/take-recorder`. The recordings stay local (gitignored); CI never needs them.
- **Metrics** from `tools/eval`: sound count, per-sound drum accuracy, best-case accuracy after ideal lane assignment, rolls, tempo error, and the stage at fault per take. Tracked on every engine change.
- **Synthetic tests** for each stage, so regressions are caught without audio files.

## v1 scope

- 4/4 only, with straight, swing and triplet grids.
- Takes up to 60 s.
- GM note map only.

## Later, behind existing seams

- Learned descriptor embedding (replaces the Describer).
- Learned pattern prior (replaces the prior tables).
- Opt-in export of takes with corrections: the paired dataset an end-to-end model would need.
- Windows release. Live trigger mode. Other metres.
