/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "PfsFontData.h"

namespace pfs
{

static juce::Typeface::Ptr loadTypeface (const char* data, int size)
{
    return juce::Typeface::createSystemTypefaceFor (data, (size_t) size);
}

juce::Typeface::Ptr Fonts::getSpaceGroteskTypeface()
{
    static auto tf = loadTypeface (PfsFontData::SpaceGroteskMedium_ttf, PfsFontData::SpaceGroteskMedium_ttfSize);
    return tf;
}

juce::Typeface::Ptr Fonts::getSpaceGroteskBoldTypeface()
{
    static auto tf = loadTypeface (PfsFontData::SpaceGroteskBold_ttf, PfsFontData::SpaceGroteskBold_ttfSize);
    return tf;
}

juce::Typeface::Ptr Fonts::getMonoTypeface()
{
    static auto tf = loadTypeface (PfsFontData::JetBrainsMonoMedium_ttf, PfsFontData::JetBrainsMonoMedium_ttfSize);
    return tf;
}

juce::Typeface::Ptr Fonts::getAudiowideTypeface()
{
    static auto tf = loadTypeface (PfsFontData::AudiowideRegular_ttf, PfsFontData::AudiowideRegular_ttfSize);
    return tf;
}

} // namespace pfs
