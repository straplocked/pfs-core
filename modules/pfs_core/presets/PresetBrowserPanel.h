/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <vector>
#include "PresetMetadata.h"
#include "../ui/Fonts.h"

namespace pfs
{

/**
 * @brief Preset browser with search, category filter, favourites and
 *        (when the manager supports it) JSON import/export.
 *
 * Manager is the plugin's PresetManager. It needs:
 *   getCategories()          -> container of juce::String
 *   getAllPresets()          -> container of items with .name, .category, .isFactory
 *   applyPreset (int)
 *   deleteUserPreset (int)
 * Optional (shows Import/Export buttons when present):
 *   importPresetFromJSON (juce::File) -> bool
 *   exportPresetToJSON (int, juce::File)
 */
template <typename Manager>
class PresetBrowserPanel : public juce::Component,
                           public juce::ListBoxModel,
                           public juce::KeyListener
{
public:
    static constexpr bool kHasImportExport = requires (Manager& m, juce::File f)
    {
        { m.importPresetFromJSON (f) };
        { m.exportPresetToJSON (0, f) };
    };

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

    PresetBrowserPanel (Manager& pm, PresetMetadataStore& store, Style styleToUse)
        : presetManager (pm), metadataStore (store), style (std::move (styleToUse))
    {
        metadataStore.load();

        searchBox.setTextToShowWhenEmpty ("Search presets...", style.textDim);
        searchBox.onTextChange = [this] { rebuildFilteredList(); };
        addAndMakeVisible (searchBox);

        refreshCategories();
        categoryFilter.onChange = [this] { rebuildFilteredList(); };
        addAndMakeVisible (categoryFilter);

        favToggle.setClickingTogglesState (true);
        favToggle.onClick = [this] { rebuildFilteredList(); };
        addAndMakeVisible (favToggle);

        listBox.setModel (this);
        listBox.setRowHeight (28);
        listBox.setColour (juce::ListBox::backgroundColourId, style.background);
        addAndMakeVisible (listBox);

        if constexpr (kHasImportExport)
        {
            for (auto* b : { &importButton, &exportButton })
            {
                b->setColour (juce::TextButton::buttonColourId, style.background.brighter (0.1f));
                b->setColour (juce::TextButton::textColourOffId, style.textBright);
                addAndMakeVisible (*b);
            }
            importButton.onClick = [this] { showImportDialog(); };
            exportButton.onClick = [this] { showExportDialog(); };
        }

        closeButton.onClick = [this] { setVisible (false); };
        addAndMakeVisible (closeButton);

        addKeyListener (this);
        rebuildFilteredList();
    }

    ~PresetBrowserPanel() override
    {
        removeKeyListener (this);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (style.background.withAlpha (0.97f));
        g.setColour (style.bevelLight);
        g.drawRect (getLocalBounds(), 1);

        g.setColour (style.textBright);
        g.setFont (Fonts::getBody (15.0f));
        g.drawText ("Preset Browser", 10, 6, 200, 20, juce::Justification::centredLeft);
    }

    void resized() override
    {
        auto bounds = getLocalBounds().reduced (8);
        bounds.removeFromTop (24); // title area

        auto topRow = bounds.removeFromTop (28);
        searchBox.setBounds (topRow.removeFromLeft (topRow.getWidth() / 2 - 4));
        topRow.removeFromLeft (8);
        categoryFilter.setBounds (topRow.removeFromLeft (topRow.getWidth() - 50));
        topRow.removeFromLeft (4);
        favToggle.setBounds (topRow);

        if constexpr (kHasImportExport)
        {
            importButton.setBounds (getWidth() - 150, 6, 50, 22);
            exportButton.setBounds (getWidth() - 94, 6, 50, 22);
        }
        closeButton.setBounds (getWidth() - 30, 6, 22, 22);

        bounds.removeFromTop (6);
        listBox.setBounds (bounds);
    }

    // ListBoxModel
    int getNumRows() override { return (int) filteredEntries.size(); }

    void paintListBoxItem (int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override
    {
        if (rowNumber < 0 || rowNumber >= (int) filteredEntries.size())
            return;

        auto& entry = filteredEntries[(size_t) rowNumber];

        if (rowIsSelected)
            g.fillAll (style.selection.withAlpha (0.25f));

        drawHeart (g, 14.0f, (float) height * 0.5f, entry.isFavorite);

        g.setColour (style.textBright);
        g.setFont (Fonts::getBody (13.0f));
        g.drawText (entry.name, 26, 0, width / 2, height, juce::Justification::centredLeft);

        g.setColour (style.textDim);
        g.setFont (Fonts::getBody (11.0f));
        g.drawText (entry.category, width / 2, 0, width / 4, height, juce::Justification::centredLeft);

        g.drawText (entry.tags.joinIntoString (", "), width * 3 / 4, 0, width / 4 - 4, height,
                    juce::Justification::centredRight);
    }

    void listBoxItemClicked (int row, const juce::MouseEvent& e) override
    {
        if (row < 0 || row >= (int) filteredEntries.size())
            return;

        auto& entry = filteredEntries[(size_t) row];

        if (e.mods.isPopupMenu())
        {
            juce::PopupMenu contextMenu;
            contextMenu.addItem (1, entry.isFavorite ? "Unfavorite" : "Favorite");
            if (! presetManager.getAllPresets()[(size_t) entry.presetIndex].isFactory)
                contextMenu.addItem (2, "Delete");

            contextMenu.showMenuAsync ({}, [this, row] (int result)
            {
                if (row < 0 || row >= (int) filteredEntries.size())
                    return;
                auto& fe = filteredEntries[(size_t) row];
                if (result == 1)
                {
                    fe.isFavorite = ! fe.isFavorite;
                    metadataStore.setFavorite (fe.name, fe.isFavorite);
                    listBox.repaint();
                }
                else if (result == 2)
                {
                    presetManager.deleteUserPreset (fe.presetIndex);
                    rebuildFilteredList();
                }
            });
            return;
        }

        if (entry.presetIndex >= 0)
            presetManager.applyPreset (entry.presetIndex);
    }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override
    {
        if (row >= 0 && row < (int) filteredEntries.size())
        {
            auto& entry = filteredEntries[(size_t) row];
            if (entry.presetIndex >= 0)
            {
                presetManager.applyPreset (entry.presetIndex);
                setVisible (false);
            }
        }
    }

    bool keyPressed (const juce::KeyPress& key, juce::Component*) override
    {
        if (key == juce::KeyPress::escapeKey)
        {
            setVisible (false);
            return true;
        }
        if (key == juce::KeyPress::returnKey)
        {
            int sel = listBox.getSelectedRow();
            if (sel >= 0 && sel < (int) filteredEntries.size())
            {
                auto& entry = filteredEntries[(size_t) sel];
                if (entry.presetIndex >= 0)
                    presetManager.applyPreset (entry.presetIndex);
                setVisible (false);
            }
            return true;
        }
        return false;
    }

    /** Re-reads presets and categories, e.g. after saving a user preset. */
    void refresh()
    {
        refreshCategories();
        rebuildFilteredList();
    }

private:
    void refreshCategories()
    {
        categoryFilter.clear (juce::dontSendNotification);
        categoryFilter.addItem ("All Categories", 1);
        auto cats = presetManager.getCategories();
        int id = 2;
        for (auto& c : cats)
            categoryFilter.addItem (c, id++);
        categoryFilter.setSelectedId (1, juce::dontSendNotification);
    }

    void drawHeart (juce::Graphics& g, float hx, float hy, bool isFavourite)
    {
        juce::Path heart;

        if (style.outlinedHeart)
        {
            const float hs = 10.0f;
            heart.startNewSubPath (hx, hy + hs * 0.35f);
            heart.cubicTo (hx - hs * 0.7f, hy - hs * 0.1f, hx - hs * 0.4f, hy - hs * 0.55f, hx, hy - hs * 0.2f);
            heart.cubicTo (hx + hs * 0.4f, hy - hs * 0.55f, hx + hs * 0.7f, hy - hs * 0.1f, hx, hy + hs * 0.35f);
            heart.closeSubPath();
            g.setColour (isFavourite ? style.favouriteOn : style.favouriteOff);
            if (isFavourite)
                g.fillPath (heart);
            else
                g.strokePath (heart, juce::PathStrokeType (1.0f));
        }
        else
        {
            const float hs = 5.0f;
            const float k = 0.52f / 0.48f;
            heart.startNewSubPath (hx, hy + hs * 0.85f);
            heart.cubicTo (hx - hs * 1.2f * k, hy + hs * 0.1f, hx - hs * 1.0f * k, hy - hs * 1.0f, hx, hy - hs * 0.3f);
            heart.cubicTo (hx + hs * 1.0f * k, hy - hs * 1.0f, hx + hs * 1.2f * k, hy + hs * 0.1f, hx, hy + hs * 0.85f);
            heart.closeSubPath();
            g.setColour (isFavourite ? style.favouriteOn : style.favouriteOff);
            g.fillPath (heart);
        }
    }

    void rebuildFilteredList()
    {
        filteredEntries.clear();

        auto& allPresets = presetManager.getAllPresets();
        juce::String query = searchBox.getText();
        bool favOnly = favToggle.getToggleState();
        int catId = categoryFilter.getSelectedId();
        juce::String selectedCat = (catId > 1) ? categoryFilter.getItemText (catId - 1) : juce::String();

        for (int i = 0; i < (int) allPresets.size(); ++i)
        {
            auto& preset = allPresets[(size_t) i];

            PresetMetadataEntry entry;
            entry.name = preset.name;
            entry.category = preset.category;
            entry.presetIndex = i;
            entry.isFavorite = metadataStore.isFavorite (preset.name);

            if (selectedCat.isNotEmpty() && entry.category != selectedCat) continue;
            if (favOnly && ! entry.isFavorite) continue;
            if (query.isNotEmpty() && ! entry.matchesSearch (query)) continue;

            filteredEntries.push_back (entry);
        }

        // Favourites first, then alphabetical
        std::sort (filteredEntries.begin(), filteredEntries.end(),
                   [] (const PresetMetadataEntry& a, const PresetMetadataEntry& b)
                   {
                       if (a.isFavorite != b.isFavorite)
                           return a.isFavorite;
                       return a.name.compareIgnoreCase (b.name) < 0;
                   });

        listBox.updateContent();
        listBox.repaint();
    }

    void showImportDialog()
    {
        if constexpr (kHasImportExport)
        {
            fileChooser = std::make_unique<juce::FileChooser> ("Import Preset", juce::File(), "*.json");
            fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [this] (const juce::FileChooser& fc)
                {
                    auto result = fc.getResult();
                    if (result != juce::File() && presetManager.importPresetFromJSON (result))
                        refresh();
                });
        }
    }

    void showExportDialog()
    {
        if constexpr (kHasImportExport)
        {
            int sel = listBox.getSelectedRow();
            if (sel < 0 || sel >= (int) filteredEntries.size())
                return;

            auto& entry = filteredEntries[(size_t) sel];
            auto suggested = juce::File::getSpecialLocation (juce::File::userDesktopDirectory)
                                 .getChildFile (juce::File::createLegalFileName (entry.name) + ".json");

            fileChooser = std::make_unique<juce::FileChooser> ("Export Preset", suggested, "*.json");
            auto presetIdx = entry.presetIndex;
            fileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                [this, presetIdx] (const juce::FileChooser& fc)
                {
                    auto result = fc.getResult();
                    if (result != juce::File())
                        presetManager.exportPresetToJSON (presetIdx, result);
                });
        }
    }

    Manager& presetManager;
    PresetMetadataStore& metadataStore;
    Style style;
    std::vector<PresetMetadataEntry> filteredEntries;

    juce::TextEditor searchBox;
    juce::ComboBox categoryFilter;
    juce::TextButton favToggle { juce::String::charToString (0x2665) }; // heart
    juce::TextButton importButton { "Import" };
    juce::TextButton exportButton { "Export" };
    juce::TextButton closeButton { "X" };
    juce::ListBox listBox;
    std::unique_ptr<juce::FileChooser> fileChooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetBrowserPanel)
};

} // namespace pfs
