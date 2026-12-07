# Beatbox

Voice sketch in, drum MIDI out. Read `docs/DESIGN.md` before changing anything.

## Build and test

```sh
# Core only: fast path, never fetches JUCE. Use this for any core or test work.
cmake -S . -B build-core -G Ninja -DBEATBOX_BUILD_PLUGIN=OFF
cmake --build build-core
ctest --test-dir build-core --output-on-failure

# Everything: VST3, AU (macOS), Standalone, tests
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
cmake --build build --target pluginval   # downloads pluginval into build/pluginval on first use, strictness 5 on the VST3
```

- Options, all ON by default: `BEATBOX_BUILD_PLUGIN`, `BEATBOX_BUILD_TESTS`, `BEATBOX_BUILD_TOOLS`. `BEATBOX_WARNINGS_AS_ERRORS` is OFF locally, ON in CI; build with it before pushing.
- Artefacts: `build/plugin/Beatbox_artefacts/<config>/{VST3,AU,Standalone}`. Plugins are not copied into system folders.
- Run one test: `build-core/tests/beatbox_core_tests "<test name or [tag]>"` (plugin: `build/tests/beatbox_plugin_tests`).
- CI (`.github/workflows/ci.yml`): macOS and Windows build Release and run CTest; macOS also runs pluginval. Windows builds VST3 and Standalone only.

## Dependencies

- Pinned in `cmake/dependencies.cmake` only (JUCE, Catch2, pffft), via the vendored `cmake/CPM.cmake`. CI keys its cache on that file. pluginval's version is in `plugin/CMakeLists.txt`.
- Sources download once per machine into `CPM_SOURCE_CACHE` (env var; default `~/.cache/CPM`, `%LOCALAPPDATA%/CPM` on Windows). CPM locks each package while downloading, so worktrees can configure at the same time. Dependency builds stay in each build tree.
- Worktrees: nothing to set; the shared cache is the default. Do not share `FETCHCONTENT_BASE_DIR` between worktrees: it shares build directories too and races.
- A download interrupted mid-way leaves a broken cache entry: delete `<cache>/<package>/<hash>` and reconfigure.

## Layout

- `core/`: static library `beatbox_core`. Public headers in `core/include/beatbox/` (`types.h`, `stages.h`, `profile.h`, `engine.h`, `midi.h`), sources in `core/src/<stage>/`.
  - Each stage directory owns its implementation: `<stage>/<name>.h` declares the stage's `<Interface>Config` and `make<Interface>(const <Interface>Config&)`; the `.cpp` defines that and the default `make<Interface>()` declared in `stages.h`. Replacing a stage touches only its directory.
  - `core/src/dsp/`: private helpers (`Fft`, `stft`, `hann`, `resample`, dB). Include as `"dsp/fft.h"`.
- `plugin/`: JUCE shell, target `Beatbox`. Subfolders `processor/`, `worker/`, `ui/`, `preview/`; includes are relative to `plugin/` (`#include "ui/editor.h"`).
  - `processor/processor.h`: `Processor` owns the APVTS (`processor/parameters.h`: `dial`, `preview`, `previewLevel`) and the `Session`; `processBlock` calls `Session::process`. Host state: magic, version, parameters as XML, then the session (`processor/saved.h`: the take as 24-bit FLAC, tempo shift, overrides, looping). `processor/profile_store.h`: `ProfileStore`, the user's `profile.json` (locked read-modify-write, atomic rename); `Session` owns one and writes lessons from the worker. In the Standalone, `processor/midi_mirror.h` mirrors the MIDI output to a virtual port named `Beatbox` where the OS has them.
  - `processor/session.h`: `Session`, the only interface the UI uses; its header comment is the threading and ownership model. Message thread: public methods. Audio thread: `Session::process` (capture, `RtHandoff::acquire`, audition, `Sequencer` looping the pattern into the MIDI output and the `PreviewKit` from `preview/`, gated by `preview`, gain `previewLevel` squared). `save`/`restore` (for `Processor`) run on any non-audio thread; restore queues the take for the worker, which analyses it again with the saved settings. Worker thread (`worker/worker.h`): engine runs, `Snapshot` publishing, polling for what the audio thread did. Results are immutable `Snapshot`s (`processor/snapshot.h`).
  - Audio-thread code gets the current `Snapshot` as a raw pointer from `RtHandoff`, valid for the block; it never allocates, locks, frees, or wakes the worker.
  - Standalone: `Processor` turns off input monitoring (`Session::setMonitoring`) so the microphone is captured but never reaches the speakers, and `createEditor` unmutes JUCE's Standalone input (muted by default for effects, with a banner) before the window decides on the banner.
  - `ui/`: `Editor` (top bar, `Stage`, dial bound to `dial`) holds no state that outlives it; it follows `Session` change messages and polls `inputLevel()`, `recordedSeconds()`, `playhead()` from a 60 Hz timer that runs only while something moves. `Stage` paints the middle (empty line, live input, analysing shimmer, lanes from `ui/lanes.h`). `Popover` draws the drum picker and the preview settings inside the editor, not as separate windows. `theme.h` has the colours (one per drum family, red only for record), the three font sizes and the LookAndFeel; `icons.h` the vector icons (no glyphs). Tests reach editor internals through `tests/plugin/support/editor_probe.h`.
  - Screenshots: `BEATBOX_SCREENSHOTS=docs/screenshots build/tests/beatbox_plugin_tests "[.screenshots]"` renders every state at 1x and 2x (`BEATBOX_SCREENSHOT_TAKE=<audio file>` uses a real take for the Ready states).
- `tests/`: Catch2 v3, target `beatbox_core_tests`; includes are relative to `tests/` (`#include "support/signals.h"`) or to `core/src/` (`#include "segment/segmenter.h"`). `support/signals.h` has the synthetic sounds and `TakeBuilder`.
- `tests/plugin/`: target `beatbox_plugin_tests` (built when `BEATBOX_BUILD_PLUGIN` is on), linked against the plugin's shared code; everything else under `tests/` is core. Add a test by adding a `.cpp` under `tests/plugin/`. Includes are relative to `tests/` or `plugin/` (`#include "processor/session.h"`). `plugin/support/harness.h`: `PluginHarness` drives a prepared `Processor` with synthetic blocks, collects its MIDI output and counts audio-thread allocations; `waitFor` polls for worker results. JUCE's message loop exists but is never dispatched. The test `main` points `ProfileStore::defaultFile()` at nothing, so tests never read or write the user's profile; a test that learns passes its own temporary file to `PluginHarness`.
- `tools/`: any subfolder with a `CMakeLists.txt` joins the build on its own.
- Sources are globbed (`CONFIGURE_DEPENDS`) in `core/`, `plugin/` and `tests/`: add files, do not edit CMake lists to register them.
- Files are `snake_case`; types `PascalCase`; functions and variables `camelCase`; constants `kName`; namespace `beatbox`.
- `.clang-format`: 4 spaces, 120 columns.

## Boundaries

- `core` has no JUCE, no file or device I/O, no threads. Same input, same output.
- `plugin` owns threads and I/O. The audio thread never allocates, locks, or runs analysis.
- The UI reads and writes through one narrow processor interface; it never touches the core.
- Each core stage is an interface with one implementation, so a learned model can replace a stage without touching its neighbours.

## Conventions

- One PR per issue, body contains `Closes #N`. Terse commit messages. No AI attribution or co-author lines.
- Comments only where code is obscure. No banner or section comments.
- Performance matters everywhere; the audio thread never allocates, locks, or does I/O.
- Follow existing patterns before inventing new ones.
