# Beatbox

Voice sketch in, drum MIDI out. Vocalise the beat in your head, get a drum pattern you can drag onto any drum instrument.

VST3, AU and Standalone. Work in progress: see [docs/DESIGN.md](docs/DESIGN.md).

![Beatbox: lanes of drums found in a sung beat, with the Literal to Produced dial below](docs/screenshots/ready@2x.png)

## Using it

1. Insert Beatbox on the track that carries your microphone (or open the Standalone app).
2. Hit **Record** and say your beat: "boom ts ka ts", any sounds you like. Hit **Stop**. Or drop an audio file on the window.
3. The pattern loops on built-in preview drums. Move the dial from **Literal** (as you said it) to **Produced** (as a drummer would play it).
4. Wrong drum? Click the lane's name and pick another. The speaker plays your own sound for that lane. **½×** and **2×** fix a tempo read at half or double.
5. Drag **MIDI** onto a drum instrument track, or onto the desktop.

In the Standalone, Space starts and stops recording, and the microphone is never played back through the speakers.

## Build

Needs CMake 3.24+, a C++20 compiler (Xcode or Visual Studio 2022), and network access on first configure. JUCE and Catch2 are downloaded once into a per-user cache (`CPM_SOURCE_CACHE`, default `~/.cache/CPM`).

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

Plugins land in `build/plugin/Beatbox_artefacts/`. For the engine and tests alone, without JUCE, add `-DBEATBOX_BUILD_PLUGIN=OFF`.

## Layout

```
core/      engine, pure C++, no JUCE (static library beatbox_core)
plugin/    JUCE shell: VST3, AU, Standalone
tests/     Catch2 tests for the core
tools/     take recorder, evaluation and prior-building tools
docs/      design
```

Licence: AGPL-3.0.

## Attribution

The context prior's tables (`core/src/prior/prior_tables.h`) are derived from the [Groove MIDI Dataset](https://magenta.tensorflow.org/datasets/groove) v1.0.0, made available by Google LLC under the [Creative Commons Attribution 4.0 International (CC BY 4.0)](https://creativecommons.org/licenses/by/4.0/) licence. The tables are statistics computed from the dataset's MIDI files (drum pitches mapped onto Beatbox's nine drums); the dataset itself is not redistributed. Paper: Jon Gillick, Adam Roberts, Jesse Engel, Douglas Eck, David Bamman. *Learning to Groove with Inverse Sequence Transformations*. International Conference on Machine Learning (ICML), 2019.
