/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>
#include "PresetActions.h"
#include "PresetMetadata.h"

namespace pfs
{

/**
 * Preset browser: the user's presets first, then the factory ones by category,
 * with search, favourites and a line on what the chosen preset is for.
 * Click loads, double-click loads and closes, right-click manages.
 */
class PresetBrowserPanel : public juce::Component,
                           private juce::ListBoxModel,
                           private juce::KeyListener,
                           private PresetLibrary::Listener
{
public:
    struct Style
    {
        juce::Colour background   { 0xff111411 };
        juce::Colour bevelLight   { 0x30ffffff };
        juce::Colour textBright   { 0xffe8f0e8 };
        juce::Colour textDim      { 0xff8a9a8a };
        juce::Colour selection    { 0xff7aff3a };
        juce::Colour favouriteOn  { 0xffff4466 };
        juce::Colour favouriteOff { 0xff8a9a8a };
        /** true: large pink heart, outlined when not a favourite (EQ, MB).
            false: small filled heart, dimmed when not a favourite (Comp, Limiter). */
        bool outlinedHeart = true;
    };

    PresetBrowserPanel (PresetLibrary&, PresetMetadataStore&, Style);
    ~PresetBrowserPanel() override;

    /** Imports files dropped on the plugin and says what came of it. */
    void importFiles (const juce::StringArray& paths) { actions.importFiles (paths); }

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;
    using juce::Component::keyPressed;

private:
    struct Row
    {
        juce::String text;
        int presetIndex = -1;       // -1: a heading
    };

    int getNumRows() override { return (int) rows.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
    void selectedRowsChanged (int) override { showHint(); }
    bool keyPressed (const juce::KeyPress&, juce::Component*) override;
    void presetChanged() override;

    void refresh();
    void rebuildRows();
    void showHint();
    void showRowMenu (int presetIndex);
    void toggleFavourite (const juce::String& name);
    int presetAt (int row) const { return juce::isPositiveAndBelow (row, (int) rows.size()) ? rows[(size_t) row].presetIndex : -1; }
    void drawHeart (juce::Graphics&, float x, float y, bool isFavourite);

    PresetLibrary& library;
    PresetMetadataStore& favourites;
    Style style;
    PresetActions actions;
    std::vector<Row> rows;
    std::vector<int> programs;      // preset of each MIDI program, empty if not in use
    juce::String message;

    juce::TextEditor searchBox;
    juce::ComboBox categoryFilter;
    juce::TextButton favToggle { juce::String::charToString (0x2665) }; // heart
    juce::TextButton saveButton { "Save as..." }, importButton { "Import..." }, exportButton { "Export..." }, folderButton { "Folder" };
    juce::TextButton closeButton { "X" };
    juce::ListBox listBox;
    juce::Rectangle<int> hintArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetBrowserPanel)
};

} // namespace pfs
