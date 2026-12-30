# pfs-core

Shared JUCE module for the Advanced plugins (Advanced EQ, Compressor, Limiter, MB).
One copy of the code every plugin used to duplicate.

## What's in it

| Path | Contents |
|---|---|
| `modules/pfs_core/ui/Fonts` | Space Grotesk Medium/Bold, JetBrains Mono Medium, Audiowide; one type scale (`pfs::Fonts`) |
| `modules/pfs_core/ui/ValueText.h` | Value formatting without "-0.0" (safe under `-ffast-math`) |
| `modules/pfs_core/ui/ScaledEditor` | Plugin window with a menu for its size and for bigger text and controls (100 to 200 %, one setting for all plugins on a computer) |
| `modules/pfs_core/utils/TripleBuffer.h` | Lock-free audio thread to UI thread transfer |
| `modules/pfs_core/analyzer/SpectrumVisualiser.h` | Spectrum display: trails, peak hold, hold-to-capture labels |
| `modules/pfs_core/help/HelpOverlay` | Hover help overlay; each plugin passes its help text lookup and colours |
| `modules/pfs_core/presets/` | Presets: `PresetLibrary` (load, save, rename, import and export; plugins derive their PresetManager from it), `PresetActions` (the menu, dialogs and drag and drop), `ProgramChange` (loading by MIDI program change), the browser panel and the favourites store |
| `modules/pfs_core/midi/MIDILearnManager.h` | Lock-free MIDI CC learn (no locks or allocation on the audio thread) |
| `modules/pfs_core/dsp/` | Cytomic TPT state variable filter (`pfs::SVFFilter`, `pfs::FilterType`) and Mid/Side helpers, linear-phase `pfs::Oversampler<N>` (all stages built in prepare, no allocation when switching) |
| `modules/pfs_core/dsp/HostBypass.h` | Bypass that keeps the track in time: dry audio delayed by the reported latency, short crossfade, no stale audio on resume |
| `modules/pfs_core/dsp/InputGuard.h` | Replaces NaN, infinite and absurdly loud input samples with silence (safe under `-ffast-math`) |
| `modules/pfs_core/link/` | Track link: instances of all Advanced plugins see each other's track name and spectrum, find where tracks clash and suggest cuts. Display only, it never touches the audio. `tools/link-check` tests it |
| `modules/pfs_core/link/SettingsLink`, `AllPluginsPanel` | Every setting of every instance can be read and changed from the others, and the window that shows them all ([All plugins in one window](docs/all-plugins.md)) |
| `test/` | `pfs_test`: conformance tests every plugin runs ([how to use it](test/README.md)) |
| `fonts/` | Embedded font files and their OFL licences |

More shared DSP (loudness meter) moves in step by step.
DSP only moves after a null test shows the sound does not change.

## Use from a plugin

Add as a submodule at `libs/pfs-core`, then in the plugin's `CMakeLists.txt`, after `add_subdirectory(JUCE)`:

```cmake
add_subdirectory(libs/pfs-core)
target_link_libraries(MyPlugin PRIVATE pfs_core pfs_core_fonts)
```

and in code:

```cpp
#include <pfs_core/pfs_core.h>
g.setFont (pfs::Fonts::getBody (11.0f));
```

## Licence

GPL-3.0-or-later (see `LICENSE`). Fonts are under the SIL Open Font License (see `fonts/OFL-*.txt`).
