/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <map>
#include <atomic>

namespace pfs
{

// Maps MIDI CC numbers to APVTS parameters.
// Real-time safe: the audio thread only reads/writes a fixed table of atomic
// parameter pointers (no locks, no String copies, no allocation). The table
// is also the source of truth for persistence.
class MIDILearnManager
{
public:
    static constexpr int kNumCCs = 128;

    MIDILearnManager (juce::AudioProcessorValueTreeState& apvtsToUse)
        : apvts (apvtsToUse)
    {
        for (auto& slot : ccTable)
            slot.store (nullptr);
    }

    // -- Learn mode (called from UI thread) --

    bool isLearning() const { return learningParam.load() != nullptr; }

    void startLearning (const juce::String& parameterID)
    {
        learningParam.store (apvts.getParameter (parameterID));
    }

    void stopLearning() { learningParam.store (nullptr); }

    juce::String getLearningParamID() const
    {
        if (auto* p = learningParam.load())
            return p->getParameterID();
        return {};
    }

    // -- Mapping management (called from UI thread) --

    void assignCC (int ccNumber, const juce::String& parameterID)
    {
        if (isValidCC (ccNumber))
            ccTable[(size_t) ccNumber].store (apvts.getParameter (parameterID));
    }

    void removeCC (int ccNumber)
    {
        if (isValidCC (ccNumber))
            ccTable[(size_t) ccNumber].store (nullptr);
    }

    void clearAll()
    {
        for (auto& slot : ccTable)
            slot.store (nullptr);
    }

    juce::String getParamForCC (int ccNumber) const
    {
        if (isValidCC (ccNumber))
            if (auto* p = ccTable[(size_t) ccNumber].load())
                return p->getParameterID();
        return {};
    }

    std::map<int, juce::String> getAllMappings() const
    {
        std::map<int, juce::String> result;
        for (int cc = 0; cc < kNumCCs; ++cc)
            if (auto* p = ccTable[(size_t) cc].load())
                result[cc] = p->getParameterID();
        return result;
    }

    // -- Audio thread processing --

    void processMidi (const juce::MidiBuffer& midiMessages)
    {
        for (const auto metadata : midiMessages)
        {
            const auto msg = metadata.getMessage();
            if (! msg.isController())
                continue;

            const int cc = msg.getControllerNumber();
            if (! isValidCC (cc))
                continue;

            // Learn mode: assign this CC to the learning parameter (one-shot)
            if (auto* toLearn = learningParam.exchange (nullptr))
                ccTable[(size_t) cc].store (toLearn);

            if (auto* param = ccTable[(size_t) cc].load())
                param->setValueNotifyingHost ((float) msg.getControllerValue() / 127.0f);
        }
    }

    // -- State persistence --

    void saveToState (juce::ValueTree& parentState) const
    {
        auto existing = parentState.getChildWithName ("MIDILearnMappings");
        if (existing.isValid())
            parentState.removeChild (existing, nullptr);

        juce::ValueTree mappingTree ("MIDILearnMappings");

        for (auto& [cc, paramID] : getAllMappings())
        {
            juce::ValueTree entry ("Mapping");
            entry.setProperty ("cc", cc, nullptr);
            entry.setProperty ("param", paramID, nullptr);
            mappingTree.addChild (entry, -1, nullptr);
        }

        parentState.addChild (mappingTree, -1, nullptr);
    }

    void loadFromState (const juce::ValueTree& parentState)
    {
        auto mappingTree = parentState.getChildWithName ("MIDILearnMappings");
        if (! mappingTree.isValid())
            return;

        clearAll();

        for (int i = 0; i < mappingTree.getNumChildren(); ++i)
        {
            auto entry = mappingTree.getChild (i);
            int cc = entry.getProperty ("cc", -1);
            juce::String paramID = entry.getProperty ("param", "").toString();
            if (isValidCC (cc) && paramID.isNotEmpty())
                assignCC (cc, paramID);
        }
    }

private:
    static bool isValidCC (int cc) { return cc >= 0 && cc < kNumCCs; }

    juce::AudioProcessorValueTreeState& apvts;

    std::array<std::atomic<juce::RangedAudioParameter*>, kNumCCs> ccTable;
    std::atomic<juce::RangedAudioParameter*> learningParam { nullptr };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MIDILearnManager)
};

} // namespace pfs
