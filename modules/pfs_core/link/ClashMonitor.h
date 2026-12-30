/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "ClashDetector.h"
#include "TrackLink.h"
#include <juce_graphics/juce_graphics.h>
#include <map>
#include <vector>

namespace pfs
{

/**
 * An editor's view of all tracks on the link: who is there, what they sound
 * like, and where they clash. Message thread only.
 *
 * Instances with the same track name (and colour, where the host tells it)
 * count as one track, represented by the last one in its chain.
 */
class ClashMonitor
{
public:
    using Bands = ClashDetector::Bands;
    using TrackId = uint32_t;   // stable while the monitor lives; 0 = none

    struct Track
    {
        TrackId id = 0;
        juce::String name;
        juce::Colour colour;            // transparent if unknown
        link::Role role = link::Role::automatic;   // as set by the user
        bool isSelf = false;            // the track this window's plugin is on
        bool ignored = false;           // left out of clashes: set by hand, or a bus by its name
        bool acceptsCuts = false;
        int hostIndex = -1;             // its place in the session, -1 if the host doesn't say
        int numInstances = 0;
        Bands levelsDb {};              // energy per band, smoothed
        Bands displayDb {};             // the same track as an analyser draws it
    };

    struct Clash
    {
        TrackId trackA = 0, trackB = 0;
        float hz = 0.0f, lowHz = 0.0f, highHz = 0.0f;
        float score = 0.0f;             // 0..1
        TrackId giveWay = 0;            // the one that should be cut
        link::CutRequest cut;
    };

    explicit ClashMonitor (const TrackLink& self);

    /** Call from a UI timer, 10 to 30 times a second. Also keeps all other
     *  instances analysing for as long as it is called. */
    void update();

    /** Sorted by name, own track first. */
    const std::vector<Track>& getTracks() const noexcept { return tracks; }
    const Track* findTrack (TrackId id) const;
    const Track* getOwnTrack() const;
    /** The track a plugin instance (TrackLink::getId()) is on. */
    const Track* getTrackOf (uint64_t instance) const;
    /** Whether that instance is the last one in its track's chain. */
    bool isLastInChain (uint64_t instance) const;
    /** The instances on a track, in the order the sound passes through them.
        It takes a second or two of playback to be sure. */
    std::vector<uint64_t> getChain (TrackId track) const;
    link::PluginKind getKindOf (uint64_t instance) const;
    /** What that instance sends out, unsmoothed. Nullptr if it is gone. */
    const Bands* getLevelsOf (uint64_t instance) const;

    /** Limits the display to one other track. 0 = all of them. */
    void setReference (TrackId id) { reference = id; }
    TrackId getReference() const noexcept { return reference; }

    /** Per band, 0..1: clashes of the own track with the reference right now. */
    const Bands& getOwnClash() const noexcept { return ownClash; }

    /** The spectrum to draw behind the own one: the reference track, or the
     *  loudest other track in each band. False if there is nothing to draw. */
    bool getReferenceLevels (Bands& out) const;

    /** Clashes that keep happening, worst first. */
    const std::vector<Clash>& getClashes() const noexcept { return clashes; }

    /** Asks the plugin on another track to add the cut. False if it can't. */
    bool sendCut (TrackId track, const link::CutRequest& cut);

    /** Sets a track's priority, whichever window it is done from. */
    void sendRole (TrackId track, link::Role role);

    /** Forgets what was heard of two tracks, for example after a cut. */
    void forgetPair (TrackId a, TrackId b);

    static bool looksLikeBus (const juce::String& trackName);
    /** Replaces automatic with a guess from the track name. */
    static link::Role effectiveRole (const Track& track);

private:
    struct Instance
    {
        uint64_t owner = 0;
        link::SlotInfo info;
        link::SlotSpectrum spectrum;
        int64_t processedUs = 0;
        float laterThanPeers = 0.0f;    // running vote on whether it is the last in the chain
        float chainPosition = -1.0f;    // running average of its place, -1 = new
        TrackId track = 0;
        int slot = -1;
        bool seen = false;
    };

    struct Pair
    {
        Bands recent {}, lasting {};
        Bands importanceA {}, importanceB {};
    };

    void readSlots (int64_t now);
    void groupTracks (float dt);
    void comparePairs (float dt, bool ownOnly);
    void rankClashes();
    bool send (const Instance& target, const link::Request& request);
    Pair& pairFor (TrackId a, TrackId b);

    const uint64_t selfId;
    juce::SharedResourcePointer<link::LinkMemory> memory;
    std::vector<Instance> instances;
    std::vector<Track> tracks;
    std::map<std::pair<TrackId, TrackId>, Pair> pairs;
    std::vector<Clash> clashes;
    Bands ownClash {};
    TrackId reference = 0, nextId = 1;
    int64_t lastUpdateMs = 0, lastFullMs = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ClashMonitor)
};

} // namespace pfs
