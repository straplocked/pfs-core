/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace pfs
{

/**
 * What a VST3 host tells about the track beyond its name: its place in the
 * session. Uses the public domain "PreSonus Plug-In Extensions", which Ableton
 * Live supports since 10.1.9, and Studio One.
 *
 * Return a pointer to one of these from AudioProcessor::getVST3ClientExtensions().
 * Other hosts and formats simply give no answer. Message thread only.
 */
class HostTrack : public juce::VST3ClientExtensions
{
public:
    HostTrack() = default;
    ~HostTrack() override;

    void setIComponentHandler (Steinberg::FUnknown*) override;

    /** Counted from 0; -1 if the host does not say. */
    int getIndex() const;

private:
    void* provider = nullptr;       // Presonus::IContextInfoProvider

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HostTrack)
};

} // namespace pfs
