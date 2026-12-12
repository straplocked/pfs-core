/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_core/juce_core.h>

/**
 * @brief Number formatting for value readouts.
 *
 * juce::String (-0.00001, 1) prints "-0.0". The plugins build with
 * -ffast-math, which also lets the compiler ignore the sign of zero, so
 * checks like `v == 0.0 ? 0.0 : v` get optimised away. Fix the finished
 * text instead: drop a leading minus when every digit is zero.
 */
namespace pfs::ValueText
{
    inline juce::String fixed (double value, int decimals)
    {
        auto text = juce::String (value, decimals);
        if (text.startsWithChar ('-') && ! text.containsAnyOf ("123456789"))
            text = text.substring (1);
        return text;
    }
}
