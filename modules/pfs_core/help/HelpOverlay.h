/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

namespace pfs
{

/**
 * @brief Transparent overlay that shows contextual help for the control under
 *        the mouse.
 *
 * Controls opt in by having a component ID. After the mouse rests on one for
 * kHoverDelayMs, the overlay asks the plugin's lookup function for the help
 * text and draws a tooltip above (or below) the control. The overlay never
 * takes mouse clicks. Its timer only runs while it is visible and on screen.
 */
class HelpOverlay : public juce::Component,
                    private juce::Timer
{
public:
    using Lookup = std::function<juce::String (const juce::String& componentID)>;

    struct Style
    {
        juce::Colour text        { 0xffe8f0e8 };
        juce::Colour fillTop     { 0xeb1a1f1a };
        juce::Colour fillBottom  { 0xe0141814 };
        juce::Colour bevelLight  { 0x30ffffff };
        juce::Colour bevelDark   { 0x60000000 };
        juce::Colour outline     { 0x80303830 };
        /** Drawn over the whole editor while the overlay is visible (transparent = none). */
        juce::Colour dimBackground { 0x00000000 };
        /** Component IDs whose whole subtree is ignored (e.g. a graph with its own tooltips). */
        juce::StringArray skipIDs;
    };

    HelpOverlay (Lookup lookupFn, Style styleToUse);
    ~HelpOverlay() override = default;

    void paint (juce::Graphics& g) override;
    void parentHierarchyChanged() override;
    void visibilityChanged() override;

    static constexpr int kHoverDelayMs = 1300;

private:
    void timerCallback() override;
    void updateTimer();
    void drawHelpTooltip (juce::Graphics& g, const juce::String& text, juce::Rectangle<int> targetBounds);
    juce::Component* findDeepestComponentWithID (juce::Component* root, juce::Point<int> pos);

    Lookup lookup;
    Style style;

    juce::String currentHelpText;
    juce::Rectangle<int> currentTargetBounds;
    juce::String lastHoveredID;
    juce::uint32 hoverStartTime = 0;
    bool tooltipVisible = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HelpOverlay)
};

} // namespace pfs
