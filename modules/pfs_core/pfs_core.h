/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*******************************************************************************
 BEGIN_JUCE_MODULE_DECLARATION

  ID:                 pfs_core
  vendor:             straplocked
  version:            0.1.0
  name:               PFS core
  description:        Shared fonts, UI helpers, analyzer and lock-free utilities for the Advanced plugins
  license:            GPL-3.0-or-later
  minimumCppStandard: 20
  dependencies:       juce_core juce_graphics juce_gui_basics juce_audio_processors juce_dsp

 END_JUCE_MODULE_DECLARATION
*******************************************************************************/

#pragma once
#define PFS_CORE_H_INCLUDED 1

#include <juce_core/juce_core.h>
#include <juce_graphics/juce_graphics.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include "utils/TripleBuffer.h"
#include "ui/ValueText.h"
#include "ui/Fonts.h"
#include "analyzer/SpectrumVisualiser.h"
#include "help/HelpOverlay.h"
#include "presets/PresetMetadata.h"
#include "presets/PresetLibrary.h"
#include "presets/ProgramChange.h"
#include "presets/PresetActions.h"
#include "presets/PresetBrowserPanel.h"
#include "midi/MIDILearnManager.h"
#include "dsp/FilterTypes.h"
#include "dsp/SVFFilter.h"
#include "dsp/MidSideProcessor.h"
#include "dsp/Oversampler.h"
#include "dsp/HostBypass.h"
#include "dsp/InputGuard.h"
#include "link/LinkMemory.h"
#include "link/TrackLink.h"
#include "link/ClashDetector.h"
#include "link/ClashMonitor.h"
#include "link/ClashView.h"
#include "link/HostTrack.h"
#include "link/SettingsLink.h"
#include "link/AllPluginsPanel.h"
#include "ui/ScaledEditor.h"
