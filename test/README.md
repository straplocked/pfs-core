# pfs_test

Conformance tests for audio plugins: what every plugin must get right, whatever
it sounds like. Header only, on top of JUCE's `UnitTest`.

## What it checks

| Check | Fails when |
|---|---|
| Layouts and sample rates | a supported channel layout or a sample rate from 44.1 to 192 kHz breaks |
| Buffer sizes | the sound depends on the host's buffer size, including empty, one-sample and oversized buffers |
| Bad input | the plugin stays broken after NaN, infinity or absurdly loud samples |
| Silence | the output does not go quiet, or contains denormals |
| State | save and load changes a setting, or loading while playing breaks the audio |
| Real-time safety | the audio thread allocates or frees memory |
| Automation | a control clicks, runs away or produces NaN when it is ramped or jumps |
| Presets | a factory preset misbehaves or does not survive save and load |
| Latency | the reported latency is not the measured one, or changes once playback starts |
| Bypass | bypassed audio is not the input delayed by the latency, or switching shifts, repeats or clicks |
| Speed | never; it logs the share of one core per setup |

## Use it in a plugin

In `tests/CMakeLists.txt`, link `pfs_test`. Then add one file to the test program:

```cpp
#define PFS_TEST_IMPLEMENTATION 1   // in exactly one .cpp: the memory hooks
#include <pfs_test/pfs_test.h>
#include "PluginProcessor.h"

static pfs::test::Config makeConfig()
{
    pfs::test::Config c;
    c.category = "MyPlugin";
    c.create = [] { return std::make_unique<MyProcessor>(); };
    c.neutral = { { "defaults", {} } };     // passes audio unchanged, apart from latency
    c.busy = { { "working hard", [] (juce::AudioProcessor& p) { pfs::test::setParam (p, "threshold", -40.0f); } } };
    return c;
}

static pfs::test::ConformanceTests conformanceTests (makeConfig());
```

`Conformance.h` describes every field of `Config`. Two lists deal with clicks:

- `mayClick`: controls that are supposed to change the sound at once.
- `knownClicks`: controls that click and should not. They are logged on every
  run, and the test fails as soon as one is fixed, so the list stays honest.

`TrackLink.h` is separate: a plugin with a `pfs::TrackLink` adds
`static pfs::test::TrackLinkTests<MyProcessor> trackLinkTests ("MyPlugin");`
to check that other tracks see its output and that its name is saved.

`Window.h` checks a window that derives from `pfs::ScaledEditor` (scales, sizes, small screens, what is remembered):

```cpp
#include <pfs_test/Window.h>
static pfs::test::WindowTests<MyProcessor> windowTests ("MyPlugin");
```

`AllPlugins.h` checks that other windows can read and change every setting, and that the plugin's own window shows the others:
`static pfs::test::AllPluginsTests<MyProcessor> allPluginsTests ("MyPlugin");`

`Presets.h` is separate too: a plugin whose PresetManager is a `pfs::PresetLibrary` adds
`static pfs::test::PresetTests<MyProcessor> presetTests ("MyPlugin", "threshold");`
with the ID of any parameter that presets set. It loads every factory preset, and tests
saving, renaming, importing, exporting and broken files. Put a
`pfs::test::TemporaryPresetFolder` at the start of `main()`, so the tests never touch the
presets of the person running them. `PFS_LIST_PRESETS=1` prints how much each preset
changes the level.

A synth has no audio input, so the latency, bypass and click checks are skipped.

## Checking the checks

`tools/test-kit-check` runs the kit on a small correct effect, which must pass,
and on 17 copies with one planted bug each, which must all be caught. Run it
after changing the kit:

```bash
cmake -S tools/test-kit-check -B build-kit -DJUCE_DIR=/path/to/JUCE
cmake --build build-kit
```
