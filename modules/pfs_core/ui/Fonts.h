/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_graphics/juce_graphics.h>

namespace pfs
{

/**
 * @brief Shared fonts for all Advanced plugins.
 *
 * Readability rules:
 *  - Body text is Space Grotesk Medium (a static instance). The variable font
 *    the plugins used to ship defaults to Light 300, which was hard to read.
 *  - Bold is the real Bold instance, not a synthetic emboldening.
 *  - Numeric readouts use JetBrains Mono Medium so values keep a fixed width.
 *  - All sizes pass through scaled(): +12 % over the original layout sizes,
 *    never below kMinHeight, so small labels stay legible on Retina.
 *
 * The font files are embedded by the pfs_core_fonts binary-data target that
 * pfs_core's CMakeLists.txt creates; link it next to pfs_core.
 */
class Fonts
{
public:
    static constexpr float kScale     = 1.12f;
    static constexpr float kMinHeight = 10.5f;

    static float scaled (float height) noexcept
    {
        return juce::jmax (kMinHeight, height * kScale);
    }

    static juce::Typeface::Ptr getSpaceGroteskTypeface();
    static juce::Typeface::Ptr getSpaceGroteskBoldTypeface();
    static juce::Typeface::Ptr getMonoTypeface();
    static juce::Typeface::Ptr getAudiowideTypeface();

    /** Body font (Space Grotesk Medium) at the given layout size. */
    static juce::Font getBody (float height)
    {
        return juce::Font (juce::FontOptions (getSpaceGroteskTypeface()).withHeight (scaled (height)));
    }

    /** Bold body font (Space Grotesk Bold, a real bold instance). */
    static juce::Font getBold (float height)
    {
        return juce::Font (juce::FontOptions (getSpaceGroteskBoldTypeface()).withHeight (scaled (height)));
    }

    /** Fixed-width font for numeric values (JetBrains Mono Medium). */
    static juce::Font getMono (float height)
    {
        // Mono glyphs are wider; 0.92 keeps values inside the same boxes.
        return juce::Font (juce::FontOptions (getMonoTypeface()).withHeight (scaled (height) * 0.92f));
    }

    /** Title/branding font (Audiowide) at the given size (not scaled). */
    static juce::Font getTitle (float height)
    {
        return juce::Font (juce::FontOptions (getAudiowideTypeface()).withHeight (height));
    }
};

} // namespace pfs
