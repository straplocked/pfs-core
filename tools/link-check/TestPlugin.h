/*
 * link-check - a small plugin with settings, for both binaries
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <pfs_core/pfs_core.h>

struct TestPlugin : juce::AudioProcessor
{
    struct Library : pfs::PresetLibrary
    {
        using PresetLibrary::PresetLibrary;
        bool isGlobal (const juce::String& id) const override { return id == "bypass"; }
    };

    explicit TestPlugin (const juce::String& track)
        : apvts (*this, &undo, "State", makeLayout()),
          presets (apvts, { "Test", "Test", juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("link-check-presets"), {}, 1 },
                   { { "Quiet", "Test", {}, true, {}, { { "threshold", -10.0f } } }, { "Loud", "Test", {}, true, {}, { { "threshold", -40.0f } } } })
    {
        link.prepare (48000.0);
        juce::AudioProcessor::TrackProperties p;
        p.name = track;
        link.setTrackProperties (p);

        pfs::SettingsPublisher::Plugin plugin;
        plugin.controls = { "threshold", "ratio", "mode", "auto" };
        plugin.shortNames = { "Thresh" };
        plugin.bypass = "bypass";
        plugin.startUndoStep = [this] { apvts.copyState(); undo.beginNewTransaction(); };
        plugin.addHandle = [this] (float, float) { ++added; return true; };
        plugin.describe = [this] (pfs::link::InstanceState& s)
        {
            s.hasCurve = s.hasReduction = s.numHandles = 1;
            s.reductionDb = -4.0f;
            auto& h = s.handles[0];
            h.hz = get ("freq");
            h.db = get ("gain");
            h.frequency = pfs::link::hashOf ("freq");
            h.gain = pfs::link::hashOf ("gain");
            for (int i = 0; i < pfs::link::kNumBands; ++i)
                s.curveDb[(size_t) i] = h.db * std::exp (-std::pow (2.0f * std::log2 (pfs::link::bandToHz ((float) i) / h.hz), 2.0f));
        };
        publisher = std::make_unique<pfs::SettingsPublisher> (link, apvts, undo, presets, plugin);
    }

    float get (const juce::String& id) const { return apvts.getRawParameterValue (id)->load(); }
    void set (const juce::String& id, float value)
    {
        auto* p = apvts.getParameter (id);
        p->setValueNotifyingHost (p->convertTo0to1 (value));
        apvts.copyState();
        undo.beginNewTransaction();
    }

    static juce::AudioProcessorValueTreeState::ParameterLayout makeLayout()
    {
        const auto knob = [] (const char* id, const char* name, float low, float high, float value, const char* unit)
        {
            return std::make_unique<juce::AudioParameterFloat> (juce::ParameterID (id, 1), name, juce::NormalisableRange<float> (low, high, 0.1f), value,
                                                                juce::AudioParameterFloatAttributes().withLabel (unit));
        };
        return { knob ("threshold", "Threshold", -60.0f, 0.0f, -20.0f, "dB"), knob ("ratio", "Ratio", 1.0f, 20.0f, 4.0f, ""),
                 std::make_unique<juce::AudioParameterChoice> (juce::ParameterID ("mode", 1), "Mode", juce::StringArray { "Clean", "Opto", "Bus" }, 0),
                 std::make_unique<juce::AudioParameterBool> (juce::ParameterID ("auto", 1), "Auto Gain", false),
                 knob ("hidden", "Hidden", 0.0f, 10.0f, 5.0f, ""), knob ("freq", "Frequency", 20.0f, 20000.0f, 1000.0f, "Hz"),
                 knob ("gain", "Gain", -12.0f, 12.0f, 0.0f, "dB"),
                 std::make_unique<juce::AudioParameterBool> (juce::ParameterID ("bypass", 1), "Bypass", false) };
    }

    const juce::String getName() const override { return "Test"; }
    void prepareToPlay (double, int) override {}
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}

    juce::UndoManager undo;
    juce::AudioProcessorValueTreeState apvts;
    Library presets;
    pfs::TrackLink link { pfs::link::PluginKind::compressor };
    int added = 0;
    std::unique_ptr<pfs::SettingsPublisher> publisher;
};
