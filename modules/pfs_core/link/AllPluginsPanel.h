/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "ClashView.h"
#include "SettingsLink.h"

namespace pfs
{

/**
 * The Advanced plugins of all tracks in one window: a row per track, a card per
 * plugin, in the order the sound passes through them. The cards show what the
 * plugin does and hold its main controls, which work as in its own window.
 *
 * Several cards can be selected; a control moved on one of them then moves by
 * the same amount on every selected plugin of the same kind.
 */
class AllPluginsPanel : public juce::Component,
                        private juce::Timer
{
public:
    static constexpr int kNumSizes = 4;

    AllPluginsPanel (TrackLink&, ClashColours);
    ~AllPluginsPanel() override;

    std::function<void()> onClose;

    static juce::String nameOf (link::PluginKind);
    static juce::Colour colourOf (link::PluginKind);

    void setSize (int size);        // of the cards, 0 to kNumSizes - 1
    using juce::Component::setSize;
    /** Shows one kind of plugin only. 0 = all. */
    void setKind (int kind);
    void setFilter (const juce::String& trackName);

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseMagnify (const juce::MouseEvent&, float scale) override;

    void refresh();                 // the timer does this 20 times a second

    // For tests
    struct CardInfo { uint64_t id; juce::String track; link::PluginKind kind; juce::Component* component; bool selected; };
    std::vector<CardInfo> getCards() const;
    juce::Rectangle<float> getControlBounds (uint64_t id, int control) const;
    juce::Point<float> getHandlePosition (uint64_t id, int handle) const;

private:
    struct CardSize { int width, graphHeight, columns, controlRows; };
    static const std::array<CardSize, kNumSizes> kSizes;
    static int heightOf (const CardSize&);

    class Card;
    class Row;
    struct Content;

    void timerCallback() override { refresh(); }
    void layOutRows();
    Card* find (uint64_t id) const;
    void select (uint64_t id, bool add);
    void maximise (uint64_t id);
    void togglePin (const juce::String& track);
    void showKindMenu();
    void showCardMenu (Card&, juce::Component* target);

    // Edits from a card. They reach every selected plugin of its kind.
    void changeControl (Card& from, int control, float normalised);
    void finish (Card& from);
    std::vector<Card*> peersOf (Card& card) const;

    TrackLink& link;
    ClashMonitor monitor;
    SettingsSession session;
    const ClashColours colours;

    juce::Label title;
    juce::TextEditor filter;
    juce::TextButton kindButton { "All types" }, smaller { "-" }, larger { "+" }, closeButton { "X" };
    juce::Viewport viewport;
    std::unique_ptr<Content> content;
    std::vector<std::unique_ptr<Row>> rows;
    std::set<uint64_t> selected;
    uint64_t maximised = 0;
    int kind = 0;
    juce::String message;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AllPluginsPanel)
};

} // namespace pfs
