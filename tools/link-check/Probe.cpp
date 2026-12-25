/*
 * link_probe - a stand-in for "another plugin": its own binary, its own statics
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <pfs_core/pfs_core.h>

#if JUCE_WINDOWS
 #define PROBE_API extern "C" __declspec (dllexport)
#else
 #define PROBE_API extern "C" __attribute__ ((visibility ("default")))
#endif

static std::unique_ptr<pfs::TrackLink> probe;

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
