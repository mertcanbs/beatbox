# Beatbox

Voice sketch in, drum MIDI out. Vocalise the beat in your head, get a drum pattern you can drag onto any drum instrument.

VST3, AU and Standalone. Work in progress: see [docs/DESIGN.md](docs/DESIGN.md).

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
