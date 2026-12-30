/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "HostTrack.h"
#include "LinkMemory.h"
#include "TrackLink.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <functional>
#include <memory>
#include <set>
#include <vector>

/**
 * @file SettingsLink.h
 * @brief Lets one plugin's window show and change the settings of all others.
 *
 * TrackLink says who is there and what they sound like; this adds what they are
 * set to. Every instance publishes all its parameters, plus a short description
 * a window can draw without knowing the plugin: its main controls with their
 * names and values as text, a curve, the dots on it and the gain reduction.
 *
 * Changes go the other way as commands. The owner carries them out on the
 * message thread, through its own parameters, so the host saves, automates and
 * undoes them as if they were made in the plugin's own window. Nothing changes
 * unless somebody moves a control, and the audio thread is not involved.
 */
namespace pfs::link
{

inline constexpr int kMaxParameters = 640;
inline constexpr int kMaxControls = 12;
inline constexpr int kMaxHandles = 24;
inline constexpr int kMaxListedPresets = 256;

/** Stands for a parameter's ID in shared memory. 0 = no parameter. */
uint32_t hashOf (const juce::String& parameterId);

template <size_t N>
void toChars (const juce::String& text, std::array<char, N>& out)
{
    out.fill (0);
    text.copyToUTF8 (out.data(), N);
}

/** Another binary wrote this, so don't rely on its terminator. */
template <size_t N>
juce::String fromChars (const std::array<char, N>& in)
{
    const auto end = std::find (in.begin(), in.end(), '\0');
    return juce::String::fromUTF8 (in.data(), (int) (end - in.begin()));
}

/** One of the plugin's main controls. */
struct ControlState
{
    enum Kind : uint32_t { knob = 0, toggle, choice };

    uint32_t parameter = 0;
    uint32_t kind = knob;
    uint32_t steps = 0;             // of a choice
    float normalised = 0.0f;
    float defaultNormalised = 0.0f;
    std::array<char, 20> name {};
    std::array<char, 28> text {};   // the value, with its unit
};

/** A dot on the curve. Parameters that are 0 can't be moved. */
struct HandleState
{
    float hz = 1000.0f, db = 0.0f, q = 1.0f;
    float dbPerGain = 1.0f;         // what 1 dB of the gain parameter does to `db`
    uint32_t colourARGB = 0xffffffff;
    uint32_t bypassed = 0;
    uint32_t frequency = 0, gain = 0, quality = 0, bypass = 0, active = 0;
};

/** What a window needs to draw one instance. */
struct InstanceState
{
    uint32_t bypassParameter = 0, bypassed = 0;
    uint32_t numControls = 0, numHandles = 0;
    uint32_t hasCurve = 0, hasReduction = 0, canAddHandle = 0;
    float reductionDb = 0.0f;                       // <= 0
    float curveRangeDb = 12.0f;
    std::array<float, kNumBands> curveDb {};        // at bandToHz()
    std::array<ControlState, kMaxControls> controls {};
    std::array<HandleState, kMaxHandles> handles {};
    std::array<char, 64> presetName {};
    uint32_t presetModified = 0;

    void setPreset (const juce::String& name, bool modified)
    {
        toChars (name, presetName);
        presetModified = modified ? 1u : 0u;
    }
};

/** All parameters, in their own units. */
struct ValueTable
{
    uint32_t count = 0;
    std::array<uint32_t, kMaxParameters> parameters {};
    std::array<float, kMaxParameters> values {};
};

struct PresetEntry
{
    std::array<char, 60> name {};
    std::array<char, 40> category {};
    uint32_t isFactory = 0;
};

struct PresetTable
{
    uint32_t count = 0;
    std::array<PresetEntry, kMaxListedPresets> presets {};
};

struct SettingsCommand
{
    enum Type : uint32_t
    {
        none = 0,
        setValue,           // parameter, a = value in its own unit
        setNormalised,      // parameter, a = 0..1
        endGesture,         // the movement is over: one undo step, one pass of automation
        undo, redo,
        copySettings,       // to the clipboard
        pasteSettings,      // from the clipboard, if they are for this plugin
        resetSettings,
        loadPreset,         // parameter = hashOf (name), a = 1 for a factory preset
        addHandle,          // a = Hz, b = dB
        listPresets         // publish the list again
    };
    uint32_t type = none;
    uint32_t parameter = 0;
    float a = 0.0f, b = 0.0f;
};

struct SettingsSlot
{
    static constexpr uint32_t kQueueSize = 256;

    std::atomic<uint64_t> owner;            // TrackLink::getId(); 0 = free
    std::atomic<int64_t> heartbeatMs;
    std::atomic<uint32_t> processId;        // set once everything below is filled in
    std::atomic<uint32_t> written, read;    // commands so far
    SeqLocked<InstanceState> state;
    SeqLocked<ValueTable> values;
    SeqLocked<PresetTable> presets;
    std::array<SettingsCommand, kQueueSize> queue;  // filled by windows, all on the host's one message thread
};

struct SettingsBlock
{
    // The number changes with the layout, and with the meaning of the values
    static constexpr const char* name = "pfs-settings-1";

    std::atomic<int64_t> lastWatchedMs;     // instances only publish while somebody looks
    std::array<SettingsSlot, kMaxSlots> slots;
};

} // namespace pfs::link

namespace pfs
{

class PresetLibrary;

/** An instance's own side. Create it at the end of the processor's constructor,
 *  destroy it first. Message thread only. */
class SettingsPublisher : private juce::Timer
{
public:
    /** What only the plugin itself knows. All of it is optional. */
    struct Plugin
    {
        /** IDs of the main controls, the most important first. */
        juce::StringArray controls;
        /** Short names for them where the parameter's own name is too long. */
        juce::StringArray shortNames;
        /** What to write behind the value (" dB", ":1") where the parameter
            gives only a number. */
        juce::StringArray units;
        juce::String bypass;
        /** Adds the curve, its dots and the gain reduction. */
        std::function<void (link::InstanceState&)> describe;
        /** False if there is no room for another dot. */
        std::function<bool (float hz, float db)> addHandle;
        /** Separates undo steps, for plugins whose undo follows the parameter tree. */
        std::function<void()> startUndoStep;
        /** Tells the track's place in the session, if the plugin has one. */
        const HostTrack* hostTrack = nullptr;
    };

    SettingsPublisher (TrackLink&, juce::AudioProcessorValueTreeState&, juce::UndoManager&, PresetLibrary&, Plugin);
    ~SettingsPublisher() override;

    /** Carries out what other windows asked for and publishes. The timer does
        this; tests without a message loop call it themselves. */
    void update();

private:
    struct Control
    {
        juce::RangedAudioParameter* parameter = nullptr;
        juce::String unit;
        link::ControlState state;
    };

    void timerCallback() override { update(); }
    bool ensureSlot (int64_t now);
    void publish (link::SettingsSlot&);
    void publishPresets (link::SettingsSlot&);
    static juce::String textOf (const Control&);
    void execute (const link::SettingsCommand&);
    juce::RangedAudioParameter* find (uint32_t parameter) const;
    void move (juce::RangedAudioParameter*, float normalised);
    void endGestures();
    void loadPreset (uint32_t name, bool isFactory);

    TrackLink& trackLink;
    juce::UndoManager& undoManager;
    PresetLibrary& presets;
    const Plugin plugin;
    juce::SharedResourcePointer<link::SharedBlock<link::SettingsBlock>> memory;

    std::vector<std::pair<uint32_t, juce::RangedAudioParameter*>> parameters;
    std::vector<Control> controls;
    std::set<juce::RangedAudioParameter*> moving;   // gestures the host was told about
    int slotIndex = -1;
    bool presetsPublished = false;
    int64_t lastEditMs = 0, lastHostCheckMs = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SettingsPublisher)
};

/** A window's view of the settings of all instances in this session. Message thread only. */
class SettingsSession
{
public:
    struct Instance
    {
        uint64_t id = 0;            // TrackLink::getId()
        link::InstanceState state;
    };

    /** Call 10 to 30 times a second while they are on screen. */
    void update();
    const std::vector<Instance>& getInstances() const { return instances; }
    const Instance* find (uint64_t id) const;

    /** Every parameter of an instance: hashOf (ID) and value. Empty if it is gone. */
    link::ValueTable getValues (uint64_t id) const;
    std::vector<link::PresetEntry> getPresets (uint64_t id) const;

    /** False if the instance is gone or too busy. */
    bool send (uint64_t id, const link::SettingsCommand&);

    bool setValue (uint64_t id, uint32_t parameter, float value)       { return send (id, { link::SettingsCommand::setValue, parameter, value, 0.0f }); }
    bool setNormalised (uint64_t id, uint32_t parameter, float value)  { return send (id, { link::SettingsCommand::setNormalised, parameter, value, 0.0f }); }
    bool endGesture (uint64_t id)                                      { return send (id, { link::SettingsCommand::endGesture, 0, 0.0f, 0.0f }); }

private:
    link::SettingsSlot* findSlot (uint64_t id) const;

    juce::SharedResourcePointer<link::SharedBlock<link::SettingsBlock>> memory;
    std::vector<Instance> instances;
};

} // namespace pfs
