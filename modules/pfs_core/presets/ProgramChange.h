/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <vector>

namespace pfs
{

class PresetLibrary;

/**
 * Loads presets by MIDI program change. A PresetLibrary has one after
 * PresetLibrary::offerProgramChange(). Off until the user switches it on.
 *
 * Programs 1 to 128 are the presets in the user's own category "Programs", by
 * name. Without such presets they are the first 128 of the whole list, factory
 * presets first.
 *
 * VST3 has no MIDI program changes: the host turns them into a parameter, which
 * JUCE only has for a plugin with several programs. So the processor also needs
 *
 *     int getNumPrograms() override              { return programs().getNumPrograms (wrapperType); }
 *     int getCurrentProgram() override           { return programs().getCurrent(); }
 *     void setCurrentProgram (int i) override    { programs().receive (i); }
 *     const juce::String getProgramName (int i) override  { return programs().getName (i); }
 */
class ProgramChange : private juce::Timer
{
public:
    static constexpr int kNumPrograms = 128;
    static constexpr const char* kCategory = "Programs";

    /** @param onParameter  switches it on; empty: the session keeps a switch */
    ProgramChange (PresetLibrary&, juce::AudioProcessorValueTreeState&, const juce::String& onParameter);
    ~ProgramChange() override { stopTimer(); }

    bool isOn() const;
    void setOn (bool);
    /** False if the plugin has a control of its own for it. */
    bool hasOwnSwitch() const { return parameter == nullptr; }

    /** Audio thread. Only takes a note: loading allocates and may read files. */
    void processMidi (const juce::MidiBuffer&);
    /** Any thread. Counts from 0. */
    void receive (int program);

    /** Loads what was received. Runs by itself on the message thread. */
    void update();

    /** The preset of each program, as an index into PresetLibrary::getAllPresets(). */
    std::vector<int> getPresets() const;

    // What the host sees
    int getNumPrograms (juce::AudioProcessor::WrapperType type) const
    {
        return type == juce::AudioProcessor::wrapperType_VST3 ? kNumPrograms : 1;
    }
    int getCurrent() const { return current.load(); }
    juce::String getName (int program) const;

    void writeState (juce::ValueTree& state) const;
    void readState (const juce::ValueTree& state);

private:
    void timerCallback() override;

    PresetLibrary& library;
    juce::RangedAudioParameter* const parameter;
    std::atomic<bool> on { false };
    std::atomic<int> pending { -1 };
    // VST3 only passes on a program that differs from the current one, so this
    // starts at the one least likely to come first.
    std::atomic<int> current { kNumPrograms - 1 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ProgramChange)
};

} // namespace pfs
