/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "LinkMemory.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace pfs
{

/**
 * One plugin instance's presence on the link: its track name, its priority and
 * the spectrum of what it sends out. Own one in the processor.
 *
 * The link only feeds displays and suggestions. It never touches the audio, so
 * a bounce cannot depend on which other tracks happened to be analysed when.
 *
 * Cost: while no plugin window is open anywhere in the session, the audio
 * thread reads the clock once per block and nothing is analysed. Otherwise it
 * also copies its output into a ring, and a background thread shared by all
 * instances of the plugin runs one FFT per instance, 20 times a second.
 */
class TrackLink
{
public:
    explicit TrackLink (link::PluginKind kind);
    ~TrackLink();

    /** Call from prepareToPlay. */
    void prepare (double sampleRate);

    /** Call at the end of processBlock with the main output. Real-time safe. */
    void pushOutput (const juce::AudioBuffer<float>& buffer) noexcept;

    /** Forward AudioProcessor::updateTrackProperties here. Hosts send the name
     *  and the colour in separate calls, so whatever is absent is kept. */
    void setTrackProperties (const juce::AudioProcessor::TrackProperties& properties);

    /** A name typed by the user wins over the host's. Empty = use the host's. */
    void setCustomName (const juce::String& name);
    juce::String getCustomName() const;

    /** The track's place in the session (HostTrack::getIndex()), -1 if unknown. */
    void setHostIndex (int index);

    /** The name others see; empty if neither the host nor the user gave one. */
    juce::String getTrackName() const;

    void setRole (link::Role role);
    link::Role getRole() const;

    /** Set this to accept cuts suggested in another track's window. Called on
     *  the message thread. */
    void setCutHandler (std::function<void (const link::CutRequest&)> handler);

    /** Called on the message thread after another window changed the role, so
     *  that the host can be told there is something to save. */
    void setChangeHandler (std::function<void()> handler);

    /** Whether this plugin's window draws the other tracks on its graph. Kept
     *  here because it is saved along with the rest. */
    void setShownOnGraph (bool shown) { shownOnGraph.store (shown); }
    bool isShownOnGraph() const { return shownOnGraph.load(); }

    /** How this plugin's window shows all plugins of the session. */
    struct Overview
    {
        bool open = false;
        int size = 1;                   // of the cards
        juce::StringArray pinned;       // track names
    };
    Overview overview;                  // message thread

    /** The role and the typed name, to store with the session (not in presets:
     *  they belong to the track, not to the sound). */
    juce::ValueTree toValueTree() const;
    void fromValueTree (const juce::ValueTree& tree);
    static inline const juce::Identifier stateType { "TrackLink" };

    uint64_t getId() const noexcept { return id; }

private:
    class Worker;
    struct Inbox;

    void service();              // worker thread, 20 times a second
    bool ensureSlot (int64_t now);
    void analyse (link::Slot& slot);
    void publishInfo (link::Slot& slot);

    const link::PluginKind kind;
    const uint64_t id;
    juce::SharedResourcePointer<link::LinkMemory> memory;
    juce::SharedResourcePointer<Worker> worker;

    // Description (message thread and worker thread)
    mutable std::mutex infoLock;
    juce::String hostName, customName;
    uint32_t colourARGB = 0;
    int hostIndex = -1;
    link::Role role = link::Role::automatic;
    bool acceptsCuts = false;
    bool infoChanged = true;
    std::atomic<bool> shownOnGraph { false };
    const std::shared_ptr<Inbox> inbox;

    // Audio thread -> worker thread. The ring is several FFT frames long, so
    // the newest frame is never overwritten while it is being copied.
    static constexpr int kMaxOrder = 14;
    static constexpr int kRingSize = 4 << kMaxOrder;
    std::vector<std::atomic<float>> ringL, ringR;
    std::atomic<uint32_t> writePosition { 0 };
    std::atomic<int64_t> processedUs { 0 };
    std::atomic<double> currentRate { 0.0 };

    // Worker thread only
    int slotIndex = -1;
    double plannedRate = 0.0;
    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> window;
    std::vector<juce::dsp::Complex<float>> timeData, freqData;
    std::vector<float> power;
    uint32_t lastPosition = 0;
    int idleTicks = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TrackLink)
};

} // namespace pfs
