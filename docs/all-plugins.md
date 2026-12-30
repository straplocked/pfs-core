# All plugins in one window

The **All** button in the header of every Advanced plugin replaces its controls by the plugins of the whole session: a row per track, a card per plugin, in the order the sound passes through them. Nothing needs to be set up. Press it again, or Esc, to go back.

![The plugins of a session in one window](images/all-plugins.png)

## What a card shows

- the spectrum of what the plugin sends out
- EQ and multiband: the curve, with a dot per band
- compressor, gate, de-esser, limiter and multiband: the gain reduction of the last five seconds, from the top, 24 dB high
- its main controls, the preset in use, and whether it is bypassed

The saturator's card has the drive, style and tone of its first band.

## What you can do

| Action | Effect |
|---|---|
| Drag a value | change it; Shift for fine steps |
| Click a list or a switch | the next entry, on or off |
| Double-click a value | back to its default |
| Drag a dot | frequency and gain; the mouse wheel over a dot sets its Q |
| Double-click a dot, or an empty place in an EQ | gain to 0 dB, or a new band |
| Alt-click or right-click a dot | bypass; the right click can also delete it |
| **Byp** | bypass |
| The arrow, or right-click a card | load a preset, copy, paste, reset, undo, redo |
| Click the name of a card; Shift or Cmd/Ctrl for several | select it |
| Double-click the name of a card | large view |
| Click a track | keep it at the top |
| **-** and **+**, or pinch | larger cards with more controls, or more of them at once |

**Several at once:** a control moved on a selected card moves by the same amount on every selected plugin of the same kind. *Select All of This Type* is in the menu of a card. Lists and switches get the same setting, and bypass too.

Every change goes through the other plugin's own parameters, so the host saves and automates it, and it can be undone there. Copy and paste use the same clipboard as the plugins' own menus.

## Order of the tracks

By name, or in the order of the session where the host tells it (VST3 in Ableton Live 10.1.9 or later, and Studio One). The order of the plugins on a track is measured while the session plays, so it takes a moment to settle.

## Limits

- It reaches the plugins that run in the same process as the window. Hosts that run plugins in separate processes, or VST3 and AU in different ones, show only their own group.
- All plugins need a version with this window. Older ones neither show up nor see the others.
- Up to 128 plugins at a time.

## For developers

`link/SettingsLink` publishes every parameter of an instance in shared memory and carries out changes from other windows; `link/AllPluginsPanel` is the window. Nothing is published while no such window is open, and the audio thread is not involved. A plugin creates a `pfs::SettingsPublisher` at the end of its constructor and calls `ScaledEditor::addAllPlugins()` at the end of its editor's. `pfs_test/AllPlugins.h` checks both.
