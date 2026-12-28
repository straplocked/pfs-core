/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <functional>
#include <utility>
#include <vector>

namespace pfs
{

class ProgramChange;

struct Preset
{
    juce::String name;
    juce::String category;
    /** What it is for and what to adjust first. Factory presets only. */
    juce::String hint;
    bool isFactory = false;
    juce::File sourceFile;                                  // user presets
    std::vector<std::pair<juce::String, float>> values;     // factory presets: what differs from the defaults
};

/**
 * Factory and user presets of a plugin: loading, saving, renaming, sharing.
 *
 * User presets are XML files in the plugin's preset folder. To share them, one
 * or many go into a single JSON file. Importing and exporting only touch
 * files, never the sound that is playing.
 *
 * A plugin derives its PresetManager from this and says which parameters are
 * not part of a sound. Message thread only, except for writeSelection() and
 * readSelection().
 */
class PresetLibrary
{
public:
    struct Info
    {
        juce::String productName;           // "Advanced EQ"
        juce::String format;                // "AdvancedEQ": names the files' contents
        juce::File userFolder;
        juce::Identifier versionProperty;   // of the state, for upgrade(); may be empty
        int version = 1;
    };

    PresetLibrary (juce::AudioProcessorValueTreeState&, Info, std::vector<Preset> factoryPresets);
    virtual ~PresetLibrary();

    const std::vector<Preset>& getAllPresets() const { return presets; }    // factory presets come first
    std::vector<juce::String> getCategories() const;
    /** Indices in the order to show them: the user's own, then the factory ones, each by category. */
    std::vector<int> getDisplayOrder() const;
    int findUserPreset (const juce::String& name) const;
    int getNumUserPresets() const;
    const Info& getInfo() const { return info; }
    juce::File getUserPresetsDirectory() const;

    void applyPreset (int index);
    void nextPreset()     { step (1); }
    void previousPreset() { step (-1); }
    /** Back to the settings of a fresh plugin. */
    void applyInit();

    int getCurrentPresetIndex() const;
    juce::String getCurrentPresetName() const;
    /** True when a setting changed since the current preset was loaded or saved. */
    bool isModified() const;

    /** Replaces a user preset of the same name. */
    bool saveCurrentAsPreset (const juce::String& name, const juce::String& category = "User");
    bool renameUserPreset (int index, const juce::String& newName, const juce::String& category);
    /** Moves the file to the trash. */
    bool deleteUserPreset (int index);
    void rescanUserPresets();

    //==========================================================================
    bool exportPresets (const std::vector<int>& indices, const juce::File&) const;
    bool exportAllUserPresets (const juce::File&) const;
    /** The current settings, saved or not. */
    bool exportCurrentSettings (const juce::String& name, const juce::File&) const;

    struct ImportResult
    {
        juce::StringArray added;        // the names they got
        int alreadyThere = 0;           // same name and settings
        juce::StringArray problems;     // one sentence per file that could not be used
        juce::String describe() const;
    };

    /** Adds the presets in JSON or XML files, and in folders of them. A preset
        that differs from one of the same name is added under a new name. */
    ImportResult importFiles (const juce::Array<juce::File>&);
    static bool canImport (const juce::StringArray& paths);

    //==========================================================================
    void copySettings() const;
    bool pasteSettings();

    /** The same for an instance that is seen from outside, such as one on another
        track: parameter IDs with their values. */
    using Values = std::vector<std::pair<juce::String, float>>;
    juce::String toClipboardText (const Values&) const;
    /** Everything that belongs to a sound, with defaults for what the text leaves
        out. Empty if the text holds no settings of this plugin. */
    Values fromClipboardText (const juce::String&) const;
    void applyValues (const Values&);

    /** The settings a new instance starts with. */
    bool saveUserDefault() const;
    void clearUserDefault() const;
    bool hasUserDefault() const;
    void applyUserDefault();

    //==========================================================================
    /** Keeps the name of the current preset in the session. */
    void writeSelection (juce::ValueTree& state) const;
    /** Call after the parameters of the session are in place. */
    void readSelection (const juce::ValueTree& state);

    /** For plugins that load presets by MIDI program change, see ProgramChange. */
    ProgramChange& offerProgramChange (const juce::String& onParameter = {});
    /** Null if the plugin does not offer it. */
    ProgramChange* getProgramChange() const { return programChange.get(); }

    /** Runs a change so that it becomes one undo step. */
    using UndoableChangeHandler = std::function<void (const std::function<void()>&)>;
    void setUndoableChangeHandler (UndoableChangeHandler h) { undoableChange = std::move (h); }

    struct Listener
    {
        virtual ~Listener() = default;
        /** Another preset is current, or the list of presets changed. */
        virtual void presetChanged() = 0;
    };
    void addListener (Listener* l)    { listeners.add (l); }
    void removeListener (Listener* l) { listeners.remove (l); }

    /** Keeps tests away from the presets of the person running them. */
    static void setFolderForTests (const juce::File& folder) { testFolder() = folder; }

protected:
    /** Belongs to the session or the screen: presets leave it alone. */
    virtual bool isGlobal (const juce::String& parameterID) const = 0;
    /** What one listens with (solo, delta...): never switched on by saved settings. */
    virtual bool isMonitoring (const juce::String&) const { return false; }
    /** Stays as it is if the preset does not mention it, instead of going to its default. */
    virtual bool keepsUnlessNamed (const juce::String&) const { return false; }
    /** Brings the state of an older version up to date. */
    virtual void upgrade (juce::ValueTree&) const {}
    virtual bool userDefaultIncludesGlobals() const { return true; }
    /** For sounds that are more than parameters, such as drawn shapes: the child
        of the plugin's state that holds them, as it is in a fresh plugin. */
    virtual juce::ValueTree getDefaultSoundData() const { return {}; }

    virtual void asOneStep (const std::function<void()>& change);
    bool applyState (const juce::ValueTree& state, bool withGlobals);

    juce::AudioProcessorValueTreeState& apvts;
    UndoableChangeHandler undoableChange;

private:
    friend class ProgramChange;

    struct Shared
    {
        juce::String name, category;
        juce::ValueTree state;
    };

    static juce::File& testFolder();

    void step (int direction);
    void rebuild();
    void select (int index);
    void notifyListeners() { listeners.call ([] (Listener& l) { l.presetChanged(); }); }

    juce::ValueTree captureState() const;
    juce::ValueTree makeState() const;
    juce::ValueTree soundDataIn (const juce::ValueTree& state) const;
    juce::ValueTree factoryState (const Preset&) const;
    juce::ValueTree stateOf (const Preset&) const;
    bool isUsable (const juce::ValueTree&) const;
    void bringUpToDate (juce::ValueTree&) const;

    std::unique_ptr<juce::XmlElement> toXml (const Shared&) const;
    juce::ValueTree fromXml (const juce::XmlElement&) const;
    juce::var toJson (const Shared&) const;
    bool writeJson (const std::vector<Shared>&, const juce::File&) const;
    bool readJson (const juce::var&, const juce::String& fallbackName, std::vector<Shared>&) const;
    bool sameSound (const juce::ValueTree&, const juce::ValueTree&) const;
    bool writePreset (const Shared&, const juce::File&) const;
    juce::File fileForNewPreset (const juce::String& name) const;
    juce::File getUserDefaultFile() const;
    std::vector<float> readSound() const;

    const Info info;
    const std::vector<Preset> factory;
    std::vector<Preset> presets;
    juce::ListenerList<Listener> listeners;

    // The session is saved on any thread
    struct Selection
    {
        juce::String name;              // empty: none
        bool isFactory = false;
        bool modified = false;          // already when the session was saved
        std::vector<float> sound;       // as it was loaded
        juce::ValueTree soundData;
    };
    mutable juce::CriticalSection selectionLock;
    Selection selection;
    std::unique_ptr<ProgramChange> programChange;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetLibrary)
};

} // namespace pfs
