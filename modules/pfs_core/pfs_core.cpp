/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "pfs_core.h"

#include "ui/Fonts.cpp"
#include "ui/ScaledEditor.cpp"
#include "help/HelpOverlay.cpp"
#include "presets/PresetLibrary.cpp"
#include "presets/ProgramChange.cpp"
#include "presets/PresetActions.cpp"
#include "presets/PresetBrowserPanel.cpp"
#include "dsp/SVFFilter.cpp"
#include "link/LinkMemory.cpp"
#include "link/TrackLink.cpp"
#include "link/ClashDetector.cpp"
#include "link/ClashMonitor.cpp"
#include "link/ClashView.cpp"
#include "link/HostTrack.cpp"
#include "link/SettingsLink.cpp"
#include "link/AllPluginsPanel.cpp"
