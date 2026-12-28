/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "PresetActions.h"
#include "ProgramChange.h"

namespace pfs
{

namespace
{
    juce::File desktop() { return juce::File::getSpecialLocation (juce::File::userDesktopDirectory); }
}

PresetActions::PresetActions (PresetLibrary& l, juce::Component& ownerToUse) : library (l), owner (ownerToUse) {}
PresetActions::~PresetActions() { stopTimer(); }

void PresetActions::addMenuItems (juce::PopupMenu& menu)
{
    juce::WeakReference<PresetActions> safe (this);
    const auto add = [&] (const juce::String& text, bool enabled, void (PresetActions::*action)())
    {
        menu.addItem (text, enabled, false, [safe, action] { if (safe != nullptr) (safe.get()->*action)(); });
    };

    const int current = library.getCurrentPresetIndex();
    const bool isOwn = current >= 0 && ! library.getAllPresets()[(size_t) current].isFactory;
    if (isOwn)
        add ("Save " + library.getCurrentPresetName().quoted(), library.isModified(), &PresetActions::save);
    add ("Save as...", true, &PresetActions::saveAs);
    menu.addSeparator();
    add ("Import presets...", true, &PresetActions::chooseFilesToImport);
    addExportItems (menu, -1);
    add ("Show my preset folder", true, &PresetActions::showFolder);
    menu.addSeparator();
    menu.addItem ("Reset all settings", [safe] { if (safe != nullptr) safe->library.applyInit(); });
}

void PresetActions::addExportItems (juce::PopupMenu& menu, int selectedPreset)
{
    juce::WeakReference<PresetActions> safe (this);
    if (juce::isPositiveAndBelow (selectedPreset, (int) library.getAllPresets().size()))
        menu.addItem ("Export " + library.getAllPresets()[(size_t) selectedPreset].name.quoted() + "...",
                      [safe, selectedPreset] { if (safe != nullptr) safe->exportPreset (selectedPreset); });
    menu.addItem ("Export the current settings...", [safe] { if (safe != nullptr) safe->exportCurrentSettings(); });
    menu.addItem ("Export all my presets...", library.getNumUserPresets() > 0, false,
                  [safe] { if (safe != nullptr) safe->exportAll(); });
}

void PresetActions::addSettingsItems (juce::PopupMenu& menu)
{
    juce::WeakReference<PresetActions> safe (this);
    menu.addSeparator();
    menu.addItem ("Copy settings", [safe] { if (safe != nullptr) safe->library.copySettings(); });
    menu.addItem ("Paste settings", [safe] { if (safe != nullptr) safe->library.pasteSettings(); });
    menu.addSeparator();
    if (auto* programs = library.getProgramChange(); programs != nullptr && programs->hasOwnSwitch())
    {
        menu.addItem ("Load presets by MIDI program change", true, programs->isOn(), [safe]
        {
            if (safe != nullptr)
                if (auto* p = safe->library.getProgramChange())
                    p->setOn (! p->isOn());
        });
        menu.addSeparator();
    }
    menu.addItem ("Start new instances with these settings", [safe] { if (safe != nullptr) safe->library.saveUserDefault(); });
    menu.addItem ("Start new instances with the factory settings", library.hasUserDefault(), false,
                  [safe] { if (safe != nullptr) safe->library.clearUserDefault(); });
}

//==============================================================================
void PresetActions::editDetails (const juce::String& title, const juce::String& button, const juce::String& name, const juce::String& category,
                                 std::function<void (const juce::String&, const juce::String&)> done)
{
    auto* window = new juce::AlertWindow (title, {}, juce::MessageBoxIconType::NoIcon, &owner);
    window->addTextEditor ("name", name, "Name:");
    window->addComboBox ("category", {}, "Category (pick one or type your own):");
    if (auto* box = window->getComboBoxComponent ("category"))
    {
        juce::StringArray categories { "User" };
        for (const auto& c : library.getCategories())
            categories.addIfNotAlreadyThere (c);
        box->addItemList (categories, 1);
        box->setEditableText (true);
        box->setText (category.isEmpty() ? "User" : category, juce::dontSendNotification);
    }
    window->addButton (button, 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    window->enterModalState (true, juce::ModalCallbackFunction::create (
        [window, safe = juce::WeakReference<PresetActions> (this), done = std::move (done)] (int result)
        {
            const auto newName = window->getTextEditorContents ("name").trim();
            if (result == 1 && safe != nullptr && newName.isNotEmpty())
                done (newName, window->getComboBoxComponent ("category")->getText().trim());
        }), true);
    if (auto* editor = window->getTextEditor ("name"))
    {
        editor->grabKeyboardFocus();
        editor->selectAll();
    }
}

void PresetActions::confirm (const juce::String& title, const juce::String& text, const juce::String& button, std::function<void()> yes)
{
    juce::AlertWindow::showAsync (juce::MessageBoxOptions().withTitle (title).withMessage (text).withButton (button).withButton ("Cancel")
                                      .withAssociatedComponent (&owner),
        [safe = juce::WeakReference<PresetActions> (this), yes = std::move (yes)] (int result)
        {
            if (result == 1 && safe != nullptr)
                yes();
        });
}

void PresetActions::saveAs()
{
    const int current = library.getCurrentPresetIndex();
    const bool isOwn = current >= 0 && ! library.getAllPresets()[(size_t) current].isFactory;
    editDetails ("Save preset", "Save", current >= 0 ? library.getCurrentPresetName() : "My preset",
                 isOwn ? library.getAllPresets()[(size_t) current].category : "User",
                 [this] (const juce::String& name, const juce::String& category)
                 {
                     const auto write = [this, name, category]
                     {
                         if (! library.saveCurrentAsPreset (name, category))
                             report ("The preset could not be saved. Is there room on the disk?");
                     };
                     library.rescanUserPresets();
                     if (library.findUserPreset (name) >= 0)
                         confirm ("Replace " + name.quoted() + "?", "You already have a preset with this name.", "Replace", write);
                     else
                         write();
                 });
}

void PresetActions::save()
{
    const int current = library.getCurrentPresetIndex();
    if (current < 0 || library.getAllPresets()[(size_t) current].isFactory)
        saveAs();
    else if (const auto preset = library.getAllPresets()[(size_t) current]; ! library.saveCurrentAsPreset (preset.name, preset.category))
        report ("The preset could not be saved. Is there room on the disk?");
}

void PresetActions::replaceWithCurrentSettings (int index)
{
    const auto preset = library.getAllPresets()[(size_t) index];
    confirm ("Replace " + preset.name.quoted() + "?", "The preset gets the current settings.", "Replace",
             [this, preset] { library.saveCurrentAsPreset (preset.name, preset.category); });
}

void PresetActions::rename (int index)
{
    const auto preset = library.getAllPresets()[(size_t) index];
    editDetails ("Rename preset", "Rename", preset.name, preset.category, [this, old = preset.name] (const juce::String& name, const juce::String& category)
    {
        if (! library.renameUserPreset (library.findUserPreset (old), name, category))
            report ("You already have a preset called " + name.quoted() + ".");
    });
}

void PresetActions::remove (int index)
{
    const auto name = library.getAllPresets()[(size_t) index].name;
    confirm ("Delete " + name.quoted() + "?", "The file goes to the trash.", "Delete",
             [this, name] { library.deleteUserPreset (library.findUserPreset (name)); });
}

//==============================================================================
void PresetActions::chooseFilesToImport()
{
    chooser = std::make_unique<juce::FileChooser> ("Import presets for " + library.getInfo().productName, desktop(), "*.json;*.xml");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::canSelectMultipleItems,
        [safe = juce::WeakReference<PresetActions> (this)] (const juce::FileChooser& fc)
        {
            juce::StringArray paths;
            for (const auto& file : fc.getResults())
                paths.add (file.getFullPathName());
            if (safe != nullptr && ! paths.isEmpty())
                safe->importFiles (paths);
        });
}

void PresetActions::importFiles (const juce::StringArray& paths)
{
    juce::Array<juce::File> files;
    for (const auto& path : paths)
        files.add (juce::File (path));
    report (library.importFiles (files).describe());
}

void PresetActions::chooseExportFile (const juce::String& suggestedName, std::function<bool (const juce::File&)> write, const juce::String& doneText)
{
    chooser = std::make_unique<juce::FileChooser> ("Export presets", desktop().getChildFile (juce::File::createLegalFileName (suggestedName) + ".json"), "*.json");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
        [safe = juce::WeakReference<PresetActions> (this), write = std::move (write), doneText] (const juce::FileChooser& fc)
        {
            const auto chosen = fc.getResult();
            if (safe == nullptr || chosen == juce::File())
                return;
            const auto file = chosen.hasFileExtension ("json") ? chosen : chosen.getSiblingFile (chosen.getFileName() + ".json");
            safe->report (write (file) ? doneText + " " + file.getFileName().quoted() + "." : file.getFileName().quoted() + " could not be written.");
        });
}

void PresetActions::exportPreset (int index)
{
    const auto preset = library.getAllPresets()[(size_t) index];
    chooseExportFile (preset.name + " - " + library.getInfo().productName,
                      [this, index, preset] (const juce::File& f)
                      {
                          // The list may have changed while the file chooser was open
                          return library.exportPresets ({ preset.isFactory ? index : library.findUserPreset (preset.name) }, f);
                      },
                      "Exported to");
}

void PresetActions::exportCurrentSettings()
{
    const auto name = library.getCurrentPresetIndex() >= 0 ? library.getCurrentPresetName() + (library.isModified() ? " (changed)" : "") : "My sound";
    chooseExportFile (name + " - " + library.getInfo().productName,
                      [this] (const juce::File& f)
                      {
                          // Named after the file the user chose
                          return library.exportCurrentSettings (f.getFileNameWithoutExtension().upToLastOccurrenceOf (" - " + library.getInfo().productName, false, false), f);
                      },
                      "Exported to");
}

void PresetActions::exportAll()
{
    library.rescanUserPresets();
    const int count = library.getNumUserPresets();
    chooseExportFile ("My " + library.getInfo().productName + " presets", [this] (const juce::File& f) { return library.exportAllUserPresets (f); },
                      "Exported " + juce::String (count) + (count == 1 ? " preset to" : " presets to"));
}

void PresetActions::showFolder()
{
    const auto folder = library.getUserPresetsDirectory();
    folder.createDirectory();
    folder.revealToUser();
}

//==============================================================================
void PresetActions::report (const juce::String& text)
{
    if (onMessage)
        onMessage (text);
    else
        juce::AlertWindow::showAsync (juce::MessageBoxOptions().withTitle ("Presets").withMessage (text).withButton ("OK")
                                          .withAssociatedComponent (&owner), nullptr);
}

juce::String PresetActions::getTitle() const { return library.getCurrentPresetName() + (library.isModified() ? " *" : ""); }

void PresetActions::onTitleChange (std::function<void (const juce::String&)> callback)
{
    titleCallback = std::move (callback);
    lastTitle.clear();
    timerCallback();
    startTimerHz (5);
}

void PresetActions::timerCallback()
{
    if (const auto title = getTitle(); title != lastTitle)
    {
        lastTitle = title;
        titleCallback (title);
    }
}

} // namespace pfs
