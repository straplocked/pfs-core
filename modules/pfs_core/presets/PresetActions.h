/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "PresetLibrary.h"

namespace pfs
{

/**
 * What one can do with presets, with the menus, dialogs and file choosers it
 * takes. Used by the header of a plugin and by the preset browser.
 */
class PresetActions : private juce::Timer
{
public:
    PresetActions (PresetLibrary&, juce::Component& ownerToUse);
    ~PresetActions() override;

    /** Save, import, export and so on. The plugin can add its own items below. */
    void addMenuItems (juce::PopupMenu&);
    /** Copy and paste, and what new instances start with. */
    void addSettingsItems (juce::PopupMenu&);
    void addExportItems (juce::PopupMenu&, int selectedPreset);

    void saveAs();
    /** Over the current user preset, or saveAs() if there is none. */
    void save();
    void rename (int index);
    void remove (int index);
    void replaceWithCurrentSettings (int index);

    void chooseFilesToImport();
    void importFiles (const juce::StringArray& paths);
    void exportPreset (int index);
    void exportAll();
    void exportCurrentSettings();
    void showFolder();

    /** Name of the current preset, with a star once it was changed. */
    juce::String getTitle() const;
    /** Called at once when set, and whenever the title changes. */
    void onTitleChange (std::function<void (const juce::String&)>);
    /** Result of an import or export. Without it, a message box shows it. */
    std::function<void (const juce::String&)> onMessage;

private:
    void timerCallback() override;
    void editDetails (const juce::String& title, const juce::String& button, const juce::String& name, const juce::String& category,
                      std::function<void (const juce::String&, const juce::String&)> done);
    void confirm (const juce::String& title, const juce::String& text, const juce::String& button, std::function<void()> yes);
    void chooseExportFile (const juce::String& suggestedName, std::function<bool (const juce::File&)> write, const juce::String& doneText);
    void report (const juce::String&);

    PresetLibrary& library;
    juce::Component& owner;
    std::unique_ptr<juce::FileChooser> chooser;
    std::function<void (const juce::String&)> titleCallback;
    juce::String lastTitle;

    JUCE_DECLARE_WEAK_REFERENCEABLE (PresetActions)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetActions)
};

/** For the editor: preset files dropped anywhere on the plugin are imported. */
class PresetDropTarget : public juce::FileDragAndDropTarget
{
public:
    bool isInterestedInFileDrag (const juce::StringArray& files) override { return PresetLibrary::canImport (files); }
    void filesDropped (const juce::StringArray& files, int, int) override
    {
        if (onPresetFiles)
            onPresetFiles (files);
    }

    std::function<void (const juce::StringArray&)> onPresetFiles;
};

} // namespace pfs
