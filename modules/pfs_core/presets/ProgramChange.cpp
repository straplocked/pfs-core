/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "ProgramChange.h"
#include "PresetLibrary.h"

namespace pfs
{

namespace
{
    const juce::Identifier kProgramChangeOn { "programChange" }, kCurrent { "program" };
    constexpr int kActiveIntervalMs = 10, kIdleIntervalMs = 250;
}

ProgramChange::ProgramChange (PresetLibrary& l, juce::AudioProcessorValueTreeState& apvts, const juce::String& onParameter)
    : library (l), parameter (onParameter.isEmpty() ? nullptr : apvts.getParameter (onParameter))
{
    jassert (onParameter.isEmpty() || parameter != nullptr);
    startTimer (kIdleIntervalMs);
}

bool ProgramChange::isOn() const { return parameter != nullptr ? parameter->getValue() >= 0.5f : on.load(); }

void ProgramChange::setOn (bool shouldBeOn)
{
    if (parameter != nullptr)
        parameter->setValueNotifyingHost (shouldBeOn ? 1.0f : 0.0f);
    else
        on = shouldBeOn;
    library.notifyListeners();      // the browser shows the numbers
}

void ProgramChange::processMidi (const juce::MidiBuffer& midi)
{
    for (const auto message : midi)
        if (message.numBytes >= 2 && (message.data[0] & 0xf0) == 0xc0)
            receive (message.data[1] & 0x7f);
}

void ProgramChange::receive (int program)
{
    if (! juce::isPositiveAndBelow (program, kNumPrograms))
        return;
    current = program;
    if (isOn())
        pending = program;
}

void ProgramChange::timerCallback()
{
    if (const int interval = isOn() ? kActiveIntervalMs : kIdleIntervalMs; getTimerInterval() != interval)
        startTimer (interval);
    update();
}

void ProgramChange::update()
{
    const int program = pending.exchange (-1);
    if (program < 0)
        return;
    const auto programs = getPresets();
    if (program >= (int) programs.size())
        return;
    const int preset = programs[(size_t) program];
    if (preset != library.getCurrentPresetIndex() || library.isModified())
        library.applyPreset (preset);
}

std::vector<int> ProgramChange::getPresets() const
{
    const auto& presets = library.getAllPresets();
    std::vector<int> own, all;
    for (int i = 0; i < (int) presets.size(); ++i)
    {
        const auto& preset = presets[(size_t) i];
        if (! preset.isFactory && preset.category.equalsIgnoreCase (kCategory))
            own.push_back (i);
        all.push_back (i);
    }
    std::stable_sort (own.begin(), own.end(), [&] (int a, int b)
    {
        return presets[(size_t) a].name.compareNatural (presets[(size_t) b].name) < 0;
    });
    auto& programs = own.empty() ? all : own;
    programs.resize (juce::jmin (programs.size(), (size_t) kNumPrograms));
    return programs;
}

juce::String ProgramChange::getName (int program) const
{
    const auto programs = getPresets();
    return juce::isPositiveAndBelow (program, (int) programs.size())
             ? library.getAllPresets()[(size_t) programs[(size_t) program]].name : juce::String();
}

void ProgramChange::writeState (juce::ValueTree& state) const
{
    if (hasOwnSwitch())
        state.setProperty (kProgramChangeOn, on.load(), nullptr);
    state.setProperty (kCurrent, current.load(), nullptr);
}

void ProgramChange::readState (const juce::ValueTree& state)
{
    if (hasOwnSwitch())
        on = (bool) state.getProperty (kProgramChangeOn, false);
    // A host may send the last program again after loading a session. That must
    // not undo what was changed since.
    current = juce::jlimit (0, kNumPrograms - 1, (int) state.getProperty (kCurrent, kNumPrograms - 1));
    pending = -1;
}

} // namespace pfs
