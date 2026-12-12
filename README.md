# pfs-core

Shared JUCE module for the Advanced plugins (Advanced EQ, Compressor, Limiter, MB).
One copy of the code every plugin used to duplicate.

## What's in it

| Path | Contents |
|---|---|
| `modules/pfs_core/ui/Fonts` | Space Grotesk Medium/Bold, JetBrains Mono Medium, Audiowide; one type scale (`pfs::Fonts`) |
| `modules/pfs_core/ui/ValueText.h` | Value formatting without "-0.0" (safe under `-ffast-math`) |
| `modules/pfs_core/utils/TripleBuffer.h` | Lock-free audio thread to UI thread transfer |
| `modules/pfs_core/analyzer/SpectrumVisualiser.h` | Spectrum display: trails, peak hold, hold-to-capture labels |
| `fonts/` | Embedded font files and their OFL licences |

More (presets, help overlay, MIDI learn, shared DSP) moves in step by step.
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
