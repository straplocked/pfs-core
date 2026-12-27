/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "ClashMonitor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

namespace pfs
{

/** Colours the plugin passes in, so that the shared views match its skin. */
struct ClashColours
{
    juce::Colour background, raised, outline, text, textDim, accent;
    juce::Colour clash      { 0xffff4d4d };
    juce::Colour otherTrack { 0xffb8a4ff };
};

/** The other tracks on a plugin's own graph: their spectrum as a thin line, the
 *  overlap in red where it hurts, and the name of who is in the way. */
struct ClashOverlay
{
    /** Maps frequency and dB to positions in the graph. */
    struct Axes
    {
        juce::Rectangle<float> area;
        std::function<float (float hz)> x;
        std::function<float (float db)> y;
        float tiltDbPerOctave = 0.0f;       // as the plugin's own analyser is tilted around 1 kHz
    };

    static void paint (juce::Graphics& g, const ClashMonitor& monitor, const Axes& axes, const ClashColours& colours);

    /** Marks one clash from the list. */
    static void paintSelection (juce::Graphics& g, const ClashMonitor::Clash& clash, const Axes& axes, const ClashColours& colours);
};

/** The side panel: all tracks with their spectra and priorities, and the worst
 *  clashes of the whole session with buttons that fix them. */
class ClashPanel : public juce::Component,
                   private juce::Timer
{
public:
    static constexpr int kWidth = 300;

    ClashPanel (TrackLink& ownLink, ClashMonitor& monitor, ClashColours colours);
    ~ClashPanel() override;

    std::function<void()> onClose;
    /** The user changed something that belongs in the saved session. */
    std::function<void()> onStateChanged;
    /** Adds the cut in this plugin. */
    std::function<bool (const link::CutRequest&)> onOwnCut;
    /** Optional: turns this track down in the clash only while the other track
     *  plays, keyed from the plugin's sidechain input. */
    std::function<bool (const link::CutRequest&, float otherLevelDb)> onDuck;

    /** The clash picked in the list, if it involves the own track. */
    const ClashMonitor::Clash* getSelected() const { return hasSelected ? &selected : nullptr; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

private:
    class TrackRow;
    class ClashRow;
    class Content;

    void timerCallback() override;
    void refresh (bool reorder = false);
    void makeCut (const ClashMonitor::Clash& clash, ClashMonitor::TrackId on);
    void showMore (const ClashMonitor::Clash& clash, juce::Component& button);
    void editOwnName();

    TrackLink& link;
    ClashMonitor& monitor;
    const ClashColours colours;

    juce::TextButton closeButton { "X" };
    /** Drawn here, because the plugins' own check boxes differ. */
    class CheckBox : public juce::ToggleButton
    {
    public:
        explicit CheckBox (const ClashColours& c) : colours (c) {}
        void paintButton (juce::Graphics&, bool isOver, bool isDown) override;
    private:
        const ClashColours& colours;
    };

    CheckBox graphToggle { colours };
    juce::ComboBox referenceBox;
    juce::Viewport viewport;
    std::unique_ptr<Content> content;
    std::unique_ptr<juce::TextEditor> nameEditor;

    juce::String referenceItems;
    ClashMonitor::Clash selected;
    bool hasSelected = false;
    juce::String notice;
    int64_t noticeUntilMs = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ClashPanel)
};

} // namespace pfs
