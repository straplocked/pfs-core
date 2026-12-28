/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "PresetBrowserPanel.h"
#include "ProgramChange.h"
#include "../ui/Fonts.h"

namespace pfs
{

namespace
{
    const juce::String kEverything = "All categories", kOwn = "My presets";
    constexpr int kHeartWidth = 26;
}

PresetBrowserPanel::PresetBrowserPanel (PresetLibrary& l, PresetMetadataStore& store, Style styleToUse)
    : library (l), favourites (store), style (std::move (styleToUse)), actions (l, *this)
{
    favourites.load();
    actions.onMessage = [this] (const juce::String& text)
    {
        message = text;
        repaint();
    };

    searchBox.setFont (Fonts::getBody (13.0f));
    searchBox.setIndents (6, 5);
    searchBox.setTextToShowWhenEmpty ("Search presets...", style.textDim);
    searchBox.onTextChange = [this] { rebuildRows(); };
    categoryFilter.onChange = [this] { rebuildRows(); };
    favToggle.setClickingTogglesState (true);
    favToggle.setTooltip ("Show favourites only");
    favToggle.onClick = [this] { rebuildRows(); };

    listBox.setModel (this);
    listBox.setRowHeight (26);
    listBox.setColour (juce::ListBox::backgroundColourId, style.background);

    saveButton.onClick = [this] { actions.saveAs(); };
    importButton.onClick = [this] { actions.chooseFilesToImport(); };
    folderButton.onClick = [this] { actions.showFolder(); };
    exportButton.onClick = [this]
    {
        juce::PopupMenu menu;
        actions.addExportItems (menu, presetAt (listBox.getSelectedRow()));
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (exportButton));
    };
    closeButton.onClick = [this] { setVisible (false); };

    for (auto* b : { &saveButton, &importButton, &exportButton, &folderButton })
    {
        b->setColour (juce::TextButton::buttonColourId, style.background.brighter (0.1f));
        b->setColour (juce::TextButton::textColourOffId, style.textBright);
    }
    for (juce::Component* c : std::initializer_list<juce::Component*> { &searchBox, &categoryFilter, &favToggle, &listBox, &saveButton,
                                                                       &importButton, &exportButton, &folderButton, &closeButton })
        addAndMakeVisible (c);

    addKeyListener (this);
    library.addListener (this);
    refresh();
}

PresetBrowserPanel::~PresetBrowserPanel()
{
    library.removeListener (this);
    removeKeyListener (this);
}

//==============================================================================
void PresetBrowserPanel::paint (juce::Graphics& g)
{
    g.fillAll (style.background.withAlpha (0.97f));
    g.setColour (style.bevelLight);
    g.drawRect (getLocalBounds(), 1);

    g.setColour (style.textBright);
    g.setFont (Fonts::getBody (15.0f));
    g.drawText ("Presets", 10, 6, 200, 20, juce::Justification::centredLeft);

    const int preset = presetAt (listBox.getSelectedRow());
    const auto hint = message.isNotEmpty() ? message
                    : preset >= 0 ? library.getAllPresets()[(size_t) preset].hint
                                  : juce::String();
    g.setColour (message.isNotEmpty() ? style.textBright : style.textDim);
    g.setFont (Fonts::getBody (11.5f));
    g.drawFittedText (hint.isNotEmpty() ? hint : "Drop preset files anywhere on the plugin to import them. Right-click a preset to manage it.",
                      hintArea, juce::Justification::centredLeft, 3, 0.9f);
}

void PresetBrowserPanel::resized()
{
    auto bounds = getLocalBounds().reduced (8);
    closeButton.setBounds (getWidth() - 30, 6, 22, 22);
    bounds.removeFromTop (24); // title area

    auto top = bounds.removeFromTop (28);
    favToggle.setBounds (top.removeFromRight (34));
    top.removeFromRight (4);
    searchBox.setBounds (top.removeFromLeft (top.getWidth() / 2 - 4));
    top.removeFromLeft (8);
    categoryFilter.setBounds (top);
    bounds.removeFromTop (6);

    auto buttons = bounds.removeFromBottom (26);
    const int width = (buttons.getWidth() - 12) / 4;
    for (auto* b : { &saveButton, &importButton, &exportButton, &folderButton })
    {
        b->setBounds (buttons.removeFromLeft (width));
        buttons.removeFromLeft (4);
    }
    bounds.removeFromBottom (4);
    hintArea = bounds.removeFromBottom (48).reduced (4, 0);
    bounds.removeFromBottom (2);
    listBox.setBounds (bounds);
}

void PresetBrowserPanel::visibilityChanged()
{
    if (! isVisible())
        return;
    message.clear();
    library.rescanUserPresets();    // other instances save presets too
}

void PresetBrowserPanel::drawHeart (juce::Graphics& g, float hx, float hy, bool isFavourite)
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

void PresetBrowserPanel::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (! juce::isPositiveAndBelow (row, getNumRows()))
        return;
    const auto& entry = rows[(size_t) row];
    if (entry.presetIndex < 0)
    {
        g.setColour (style.textDim);
        g.setFont (Fonts::getBold (11.0f));
        g.drawText (entry.text, 8, 0, width - 12, height - 2, juce::Justification::bottomLeft);
        g.setColour (style.bevelLight);
        g.fillRect (8, height - 1, width - 16, 1);
        return;
    }

    if (selected)
        g.fillAll (style.selection.withAlpha (0.25f));
    drawHeart (g, 14.0f, (float) height * 0.5f, favourites.isFavorite (entry.text));
    g.setColour (entry.presetIndex == library.getCurrentPresetIndex() ? style.selection.brighter (0.2f) : style.textBright);
    g.setFont (Fonts::getBody (13.0f));
    const int numberWidth = programs.empty() ? 0 : 28;
    g.drawText (entry.text, kHeartWidth, 0, width - kHeartWidth - 4 - numberWidth, height, juce::Justification::centredLeft);
    if (const auto program = std::find (programs.begin(), programs.end(), entry.presetIndex); program != programs.end())
    {
        g.setColour (style.textDim);
        g.setFont (Fonts::getBody (11.0f));
        g.drawText (juce::String (program - programs.begin() + 1), width - numberWidth - 6, 0, numberWidth, height, juce::Justification::centredRight);
    }
}

//==============================================================================
void PresetBrowserPanel::toggleFavourite (const juce::String& name)
{
    favourites.setFavorite (name, ! favourites.isFavorite (name));
    if (favToggle.getToggleState())
        rebuildRows();
    else
        listBox.repaint();
}

void PresetBrowserPanel::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    const int preset = presetAt (row);
    if (preset < 0)
        return;
    if (e.mods.isPopupMenu())
        showRowMenu (preset);
    else if (e.getEventRelativeTo (&listBox).x < kHeartWidth)
        toggleFavourite (library.getAllPresets()[(size_t) preset].name);
    else
        library.applyPreset (preset);
}

void PresetBrowserPanel::listBoxItemDoubleClicked (int row, const juce::MouseEvent& e)
{
    // The first click loaded it
    if (presetAt (row) >= 0 && e.getEventRelativeTo (&listBox).x >= kHeartWidth)
        setVisible (false);
}

void PresetBrowserPanel::showRowMenu (int index)
{
    const auto preset = library.getAllPresets()[(size_t) index];
    juce::Component::SafePointer<PresetBrowserPanel> safe (this);
    // The list may have changed by the time something is chosen
    const auto item = [&] (juce::PopupMenu& menu, const juce::String& text, std::function<void (PresetBrowserPanel&, int)> action)
    {
        menu.addItem (text, [safe, preset, action = std::move (action)]
        {
            if (safe == nullptr)
                return;
            const auto& all = safe->library.getAllPresets();
            for (size_t i = 0; i < all.size(); ++i)
                if (all[i].name == preset.name && all[i].isFactory == preset.isFactory)
                    return action (*safe, (int) i);
        });
    };

    juce::PopupMenu menu;
    item (menu, "Load", [] (PresetBrowserPanel& p, int i) { p.library.applyPreset (i); });
    item (menu, favourites.isFavorite (preset.name) ? "Remove from favourites" : "Add to favourites",
          [] (PresetBrowserPanel& p, int i) { p.toggleFavourite (p.library.getAllPresets()[(size_t) i].name); });
    item (menu, "Export...", [] (PresetBrowserPanel& p, int i) { p.actions.exportPreset (i); });
    if (! preset.isFactory)
    {
        menu.addSeparator();
        item (menu, "Rename or move...", [] (PresetBrowserPanel& p, int i) { p.actions.rename (i); });
        item (menu, "Replace with the current settings...", [] (PresetBrowserPanel& p, int i) { p.actions.replaceWithCurrentSettings (i); });
        item (menu, "Delete...", [] (PresetBrowserPanel& p, int i) { p.actions.remove (i); });
    }
    menu.showMenuAsync (juce::PopupMenu::Options());
}

bool PresetBrowserPanel::keyPressed (const juce::KeyPress& key, juce::Component*)
{
    if (key == juce::KeyPress::escapeKey)
    {
        setVisible (false);
        return true;
    }
    if (key == juce::KeyPress::returnKey)
    {
        if (const int preset = presetAt (listBox.getSelectedRow()); preset >= 0)
        {
            library.applyPreset (preset);
            setVisible (false);
        }
        return true;
    }
    return false;
}

void PresetBrowserPanel::showHint()
{
    message.clear();
    repaint (hintArea);
}

//==============================================================================
void PresetBrowserPanel::presetChanged()
{
    const auto text = message;
    refresh();
    message = text;     // an import changes the list, and its result should stay
}

void PresetBrowserPanel::refresh()
{
    const auto chosen = categoryFilter.getText();
    juce::StringArray items { kEverything };
    if (library.getNumUserPresets() > 0)
        items.add (kOwn);
    for (const auto& category : library.getCategories())
        if (category != "User")
            items.addIfNotAlreadyThere (category);
    categoryFilter.clear (juce::dontSendNotification);
    categoryFilter.addItemList (items, 1);
    categoryFilter.setSelectedItemIndex (juce::jmax (0, items.indexOf (chosen)), juce::dontSendNotification);
    rebuildRows();
}

void PresetBrowserPanel::rebuildRows()
{
    rows.clear();
    const auto* programChange = library.getProgramChange();
    programs = programChange != nullptr && programChange->isOn() ? programChange->getPresets() : std::vector<int>();
    const auto& all = library.getAllPresets();
    const auto query = searchBox.getText().trim();
    const auto chosen = categoryFilter.getText();

    juce::String heading;
    for (const int i : library.getDisplayOrder())
    {
        const auto& preset = all[(size_t) i];
        if (chosen == kOwn ? preset.isFactory : chosen != kEverything && chosen.isNotEmpty() && preset.category != chosen)
            continue;
        if (favToggle.getToggleState() && ! favourites.isFavorite (preset.name))
            continue;

        bool matches = true;    // every word somewhere
        for (const auto& word : juce::StringArray::fromTokens (query, true))
            matches = matches && (preset.name + " " + preset.category + " " + preset.hint).containsIgnoreCase (word);
        if (! matches)
            continue;

        const auto group = preset.isFactory ? preset.category : preset.category == "User" ? kOwn : kOwn + ": " + preset.category;
        if (group != heading)
            rows.push_back ({ group });
        heading = group;
        rows.push_back ({ preset.name, i });
    }

    listBox.updateContent();
    const int current = library.getCurrentPresetIndex();
    int row = -1;
    for (size_t i = 0; i < rows.size(); ++i)
        if (current >= 0 && rows[i].presetIndex == current)
            row = (int) i;
    if (row >= 0)
        listBox.selectRow (row, ! isShowing());
    else
        listBox.deselectAllRows();
    listBox.repaint();
    repaint();
}

} // namespace pfs
