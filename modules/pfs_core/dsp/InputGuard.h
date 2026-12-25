/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <cstdint>
#include <cstring>

namespace pfs
{

/**
 * Replaces NaN, infinity and absurd samples (above +120 dBFS) with silence.
 *
 * One such sample from another plugin otherwise stays in every filter and
 * envelope for good, and the track is dead until the session is reloaded.
 * Works on the bits, so -ffast-math cannot optimise the check away.
 */
inline void removeInvalidSamples (juce::AudioBuffer<float>& buffer) noexcept
{
    constexpr std::uint32_t limit = 0x49742400;     // 1.0e6f
    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
    {
        float* x = buffer.getWritePointer (ch);
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            std::uint32_t bits;
            std::memcpy (&bits, x + i, sizeof (bits));
            bits = (bits & 0x7fffffffu) > limit ? 0u : bits;
            std::memcpy (x + i, &bits, sizeof (bits));
        }
    }
}

} // namespace pfs
