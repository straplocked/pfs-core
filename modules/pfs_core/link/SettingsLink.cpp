/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "SettingsLink.h"

namespace pfs
{

using namespace link;

namespace link
{
    uint32_t hashOf (const juce::String& parameterId)
    {
        uint32_t h = 2166136261u;       // FNV-1a
        for (auto* p = parameterId.toRawUTF8(); *p != 0; ++p)
            h = (h ^ (uint32_t) (uint8_t) *p) * 16777619u;
        return h == 0 ? 1u : h;
    }
}

namespace
{
    constexpr int kIdlePublishMs = 250, kWatchedPublishMs = 33;
    constexpr int64_t kWatchedForMs = 1000;
    constexpr int64_t kGestureTimeoutMs = 3000;     // the other window was closed in the middle of a movement

    bool isAlive (const SettingsSlot& slot, int64_t now)
    {
        return slot.owner.load() != 0 && slot.processId.load() == LinkMemory::currentProcessId()
            && std::abs (now - slot.heartbeatMs.load()) <= kStaleMs;
    }
}

//==============================================================================
SettingsPublisher::SettingsPublisher (TrackLink& link, juce::AudioProcessorValueTreeState& apvts, juce::UndoManager& undo,
                                      PresetLibrary& library, Plugin p)
    : trackLink (link), undoManager (undo), presets (library), plugin (std::move (p))
{
    for (auto* parameter : apvts.processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (parameter))
            parameters.emplace_back (hashOf (ranged->getParameterID()), ranged);
    std::sort (parameters.begin(), parameters.end());
    jassert ((int) parameters.size() <= kMaxParameters);
    jassert (std::adjacent_find (parameters.begin(), parameters.end(), [] (auto& a, auto& b) { return a.first == b.first; }) == parameters.end());

    jassert (plugin.controls.size() <= kMaxControls);
    for (int i = 0; i < juce::jmin (kMaxControls, plugin.controls.size()); ++i)
    {
        Control c;
        c.parameter = apvts.getParameter (plugin.controls[i]);
        jassert (c.parameter != nullptr);
        if (c.parameter == nullptr)
            continue;
        c.unit = plugin.units[i];
        c.state.parameter = hashOf (plugin.controls[i]);
        c.state.kind = dynamic_cast<juce::AudioParameterBool*> (c.parameter) != nullptr   ? ControlState::toggle
                     : dynamic_cast<juce::AudioParameterChoice*> (c.parameter) != nullptr ? ControlState::choice
                                                                                          : ControlState::knob;
        c.state.steps = c.state.kind == ControlState::knob ? 0u : (uint32_t) juce::jmax (2, c.parameter->getNumSteps());
        c.state.defaultNormalised = c.parameter->getDefaultValue();
        c.state.normalised = -1.0f;     // the text is still missing
        const auto shortName = plugin.shortNames[i];
        toChars (shortName.isNotEmpty() ? shortName : c.parameter->getName (19), c.state.name);
        controls.push_back (c);
    }

    startTimer (kIdlePublishMs);
}

SettingsPublisher::~SettingsPublisher()
{
    stopTimer();
    endGestures();
    if (slotIndex >= 0)
    {
        auto expected = trackLink.getId();
        memory->get().slots[(size_t) slotIndex].owner.compare_exchange_strong (expected, 0);
    }
}

bool SettingsPublisher::ensureSlot (int64_t now)
{
    const auto id = trackLink.getId();
    auto& slots = memory->get().slots;
    if (slotIndex >= 0 && slots[(size_t) slotIndex].owner.load() == id)
        return true;

    slotIndex = -1;
    for (size_t i = 0; i < slots.size(); ++i)
    {
        auto& slot = slots[i];
        auto current = slot.owner.load();
        if (current != 0 && std::abs (now - slot.heartbeatMs.load()) < kStaleMs)
            continue;
        if (! slot.owner.compare_exchange_strong (current, id))
            continue;

        // Windows skip slots without a process id, so it goes in last
        slot.processId.store (0);
        slot.heartbeatMs.store (now);
        slot.read.store (0);
        slot.written.store (0);
        presetsPublished = false;
        slotIndex = (int) i;
        return true;
    }
    return false;       // all taken: this instance simply isn't seen
}

void SettingsPublisher::update()
{
    const auto now = nowMs();
    const bool watched = now - memory->get().lastWatchedMs.load() <= kWatchedForMs;
    if (const int interval = watched ? kWatchedPublishMs : kIdlePublishMs; getTimerInterval() != interval)
        startTimer (interval);

    if (plugin.hostTrack != nullptr && watched && now - lastHostCheckMs > 1000)     // tracks get moved
    {
        lastHostCheckMs = now;
        trackLink.setHostIndex (plugin.hostTrack->getIndex());
    }

    if (! ensureSlot (now))
        return;
    auto& slot = memory->get().slots[(size_t) slotIndex];
    slot.heartbeatMs.store (now);

    const auto written = slot.written.load (std::memory_order_acquire);
    auto read = slot.read.load();
    if (read != written)
    {
        for (; read != written; ++read)
            execute (slot.queue[read % SettingsSlot::kQueueSize]);
        slot.read.store (read, std::memory_order_release);
        lastEditMs = now;
    }
    else if (! moving.empty() && now - lastEditMs > kGestureTimeoutMs)
    {
        endGestures();
    }

    if (watched || slot.processId.load() == 0)
    {
        publish (slot);
        if (watched && ! presetsPublished)
            publishPresets (slot);
        slot.processId.store (LinkMemory::currentProcessId());
    }
}

void SettingsPublisher::publish (SettingsSlot& slot)
{
    ValueTable table;
    table.count = (uint32_t) juce::jmin ((size_t) kMaxParameters, parameters.size());
    for (size_t i = 0; i < table.count; ++i)
    {
        table.parameters[i] = parameters[i].first;
        table.values[i] = parameters[i].second->convertFrom0to1 (parameters[i].second->getValue());
    }
    slot.values.write (table);

    InstanceState state;
    for (auto& c : controls)
    {
        if (const float now = c.parameter->getValue(); ! juce::exactlyEqual (now, c.state.normalised))
        {
            c.state.normalised = now;
            toChars (textOf (c), c.state.text);
        }
        state.controls[state.numControls++] = c.state;
    }
    if (plugin.bypass.isNotEmpty())
    {
        state.bypassParameter = hashOf (plugin.bypass);
        if (const auto* p = find (state.bypassParameter))
            state.bypassed = p->getValue() >= 0.5f ? 1u : 0u;
    }
    state.canAddHandle = plugin.addHandle != nullptr ? 1u : 0u;
    state.setPreset (presets.getCurrentPresetName(), presets.isModified());
    if (plugin.describe)
        plugin.describe (state);
    slot.state.write (state);
}

juce::String SettingsPublisher::textOf (const Control& c)
{
    auto text = c.parameter->getCurrentValueAsText().trim();
    if (c.state.kind == ControlState::knob && c.unit.isNotEmpty() && ! text.containsAnyOf ("abcdefghijklmnopqrstuvwxyz"))
    {
        const float value = c.parameter->convertFrom0to1 (c.parameter->getValue()), size = std::abs (value);
        return ValueText::fixed (value, size >= 100.0f ? 0 : size < 1.0f && c.unit == " ms" ? 2 : 1) + c.unit;
    }
    if (const auto unit = c.parameter->getLabel().trim(); unit.isNotEmpty() && ! text.endsWithIgnoreCase (unit))
        text << " " << unit;
    return text;
}

void SettingsPublisher::publishPresets (SettingsSlot& slot)
{
    presets.rescanUserPresets();        // another instance may have saved one
    auto table = std::make_unique<PresetTable>();
    for (const int index : presets.getDisplayOrder())
    {
        if (table->count == (uint32_t) kMaxListedPresets)
            break;
        const auto& preset = presets.getAllPresets()[(size_t) index];
        auto& entry = table->presets[table->count++];
        toChars (preset.name, entry.name);
        toChars (preset.category, entry.category);
        entry.isFactory = preset.isFactory ? 1u : 0u;
    }
    slot.presets.write (*table);
    presetsPublished = true;
}

juce::RangedAudioParameter* SettingsPublisher::find (uint32_t parameter) const
{
    const auto it = std::lower_bound (parameters.begin(), parameters.end(), parameter,
                                      [] (const auto& entry, uint32_t wanted) { return entry.first < wanted; });
    return it != parameters.end() && it->first == parameter ? it->second : nullptr;
}

void SettingsPublisher::move (juce::RangedAudioParameter* p, float normalised)
{
    if (juce::exactlyEqual (normalised, p->getValue()))
        return;
    if (moving.empty() && plugin.startUndoStep)
        plugin.startUndoStep();
    if (moving.insert (p).second)
        p->beginChangeGesture();
    p->setValueNotifyingHost (normalised);
}

void SettingsPublisher::endGestures()
{
    if (moving.empty())
        return;
    for (auto* p : moving)
        p->endChangeGesture();
    moving.clear();
    if (plugin.startUndoStep)
        plugin.startUndoStep();
}

void SettingsPublisher::loadPreset (uint32_t name, bool isFactory)
{
    const auto& all = presets.getAllPresets();
    for (size_t i = 0; i < all.size(); ++i)
    {
        // Listed names are cut to the size of the entry
        PresetEntry entry;
        toChars (all[i].name, entry.name);
        if (all[i].isFactory == isFactory && hashOf (fromChars (entry.name)) == name)
        {
            presets.applyPreset ((int) i);
            return;
        }
    }
}

void SettingsPublisher::execute (const SettingsCommand& command)
{
    // Another plugin binary wrote this: trust nothing
    if (! std::isfinite (command.a) || ! std::isfinite (command.b))
        return;

    switch (command.type)
    {
        case SettingsCommand::setValue:
            if (auto* p = find (command.parameter))
                move (p, p->convertTo0to1 (p->getNormalisableRange().snapToLegalValue (command.a)));
            break;
        case SettingsCommand::setNormalised:
            if (auto* p = find (command.parameter))
                move (p, p->convertTo0to1 (p->convertFrom0to1 (juce::jlimit (0.0f, 1.0f, command.a))));   // on a legal step
            break;
        case SettingsCommand::endGesture:    endGestures(); break;
        case SettingsCommand::undo:          endGestures(); undoManager.undo(); break;
        case SettingsCommand::redo:          endGestures(); undoManager.redo(); break;
        case SettingsCommand::copySettings:  endGestures(); presets.copySettings(); break;
        case SettingsCommand::pasteSettings: endGestures(); presets.pasteSettings(); break;
        case SettingsCommand::resetSettings: endGestures(); presets.applyInit(); break;
        case SettingsCommand::loadPreset:    endGestures(); loadPreset (command.parameter, command.a >= 0.5f); break;
        case SettingsCommand::addHandle:
            endGestures();
            if (plugin.addHandle)
                plugin.addHandle (command.a, command.b);
            break;
        case SettingsCommand::listPresets:   presetsPublished = false; break;
        default: break;
    }
}

//==============================================================================
void SettingsSession::update()
{
    const auto now = nowMs();
    auto& block = memory->get();
    block.lastWatchedMs.store (now);

    std::vector<Instance> next;
    for (auto& slot : block.slots)
    {
        if (! isAlive (slot, now))
            continue;
        Instance i;
        i.id = slot.owner.load();
        if (slot.state.read (i.state))
        {
            i.state.numControls = juce::jmin (i.state.numControls, (uint32_t) kMaxControls);
            i.state.numHandles = juce::jmin (i.state.numHandles, (uint32_t) kMaxHandles);
            next.push_back (i);
        }
        else if (const auto* old = find (i.id))
        {
            next.push_back (*old);      // caught in the middle of a write
        }
    }
    instances = std::move (next);
}

const SettingsSession::Instance* SettingsSession::find (uint64_t id) const
{
    for (const auto& i : instances)
        if (i.id == id)
            return &i;
    return nullptr;
}

SettingsSlot* SettingsSession::findSlot (uint64_t id) const
{
    const auto now = nowMs();
    for (auto& slot : memory->get().slots)
        if (slot.owner.load() == id && isAlive (slot, now))
            return &slot;
    return nullptr;
}

ValueTable SettingsSession::getValues (uint64_t id) const
{
    ValueTable table;
    if (const auto* slot = findSlot (id))
        slot->values.read (table);
    table.count = juce::jmin (table.count, (uint32_t) kMaxParameters);
    return table;
}

std::vector<PresetEntry> SettingsSession::getPresets (uint64_t id) const
{
    auto table = std::make_unique<PresetTable>();
    if (const auto* slot = findSlot (id))
        slot->presets.read (*table);
    const auto count = (std::ptrdiff_t) juce::jmin (table->count, (uint32_t) kMaxListedPresets);
    return { table->presets.begin(), table->presets.begin() + count };
}

bool SettingsSession::send (uint64_t id, const SettingsCommand& command)
{
    auto* slot = findSlot (id);
    if (slot == nullptr)
        return false;
    const auto written = slot->written.load();
    if (written - slot->read.load (std::memory_order_acquire) >= SettingsSlot::kQueueSize)
        return false;
    slot->queue[written % SettingsSlot::kQueueSize] = command;
    slot->written.store (written + 1, std::memory_order_release);
    return true;
}

} // namespace pfs
