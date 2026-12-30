/*
 * link_probe - a stand-in for "another plugin": its own binary, its own statics
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "TestPlugin.h"

#if JUCE_WINDOWS
 #define PROBE_API extern "C" __declspec (dllexport)
#else
 #define PROBE_API extern "C" __attribute__ ((visibility ("default")))
#endif

static std::unique_ptr<pfs::TrackLink> probe;
static std::unique_ptr<TestPlugin> plugin;

PROBE_API void probeStart (const char* name)
{
    probe = std::make_unique<pfs::TrackLink> (pfs::link::PluginKind::compressor);
    probe->prepare (48000.0);
    juce::AudioProcessor::TrackProperties p;
    p.name = juce::String::fromUTF8 (name);
    probe->setTrackProperties (p);
}

PROBE_API void probePush (float* left, float* right, int numSamples)
{
    float* channels[] = { left, right };
    probe->pushOutput (juce::AudioBuffer<float> (channels, 2, numSamples));
}

PROBE_API void probeStop() { probe.reset(); }

// A whole plugin with settings
PROBE_API uint64_t pluginStart (const char* track)
{
    juce::MessageManager::getInstance();
    plugin = std::make_unique<TestPlugin> (track);
    return plugin->link.getId();
}
PROBE_API void pluginUpdate()                { plugin->publisher->update(); }
PROBE_API float pluginGet (const char* id)   { return plugin->get (id); }
PROBE_API void pluginStop()
{
    plugin.reset();
    juce::DeletedAtShutdown::deleteAll();
    juce::MessageManager::deleteInstance();
}
