/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "ClashMonitor.h"

namespace pfs
{

using namespace link;

namespace
{
    constexpr float kRecentSeconds = 0.4f;    // red area on the graph
    constexpr float kLastingSeconds = 4.0f;   // clash list
    constexpr float kListThreshold = 0.2f;
    constexpr int kMaxClashes = 24;

    juce::String text (const std::array<char, 64>& utf8)
    {
        // Another process writes this, so don't rely on its terminator
        const auto end = std::find (utf8.begin(), utf8.end(), '\0');
        return juce::String::fromUTF8 (utf8.data(), (int) (end - utf8.begin()));
    }

    bool hasWord (const juce::String& name, std::initializer_list<const char*> words)
    {
        const auto tokens = juce::StringArray::fromTokens (name.toLowerCase(), " -_./()[]0123456789", {});
        for (auto* w : words)
            if (tokens.contains (w))
                return true;
        return false;
    }

    int priority (Role r)
    {
        return r == Role::lead ? 2 : r == Role::background ? 0 : 1;
    }
}

ClashMonitor::ClashMonitor (const TrackLink& self) : selfId (self.getId()) {}

bool ClashMonitor::looksLikeBus (const juce::String& name)
{
    return hasWord (name, { "master", "main", "mix", "bus", "buss", "group", "submix" });
}

Role ClashMonitor::effectiveRole (const Track& t)
{
    if (t.role != Role::automatic)
        return t.role;
    if (hasWord (t.name, { "backing", "bv", "bvs", "bgv", "bgvs", "pad", "pads", "room", "ambience", "fx" }))
        return Role::background;
    if (hasWord (t.name, { "vocal", "vocals", "vox", "voice", "lead", "solo" }))
        return Role::lead;
    return Role::support;
}

const ClashMonitor::Track* ClashMonitor::findTrack (TrackId id) const
{
    for (auto& t : tracks)
        if (t.id == id)
            return &t;
    return nullptr;
}

const ClashMonitor::Track* ClashMonitor::getOwnTrack() const
{
    for (auto& t : tracks)
        if (t.isSelf)
            return &t;
    return nullptr;
}

const ClashMonitor::Track* ClashMonitor::getTrackOf (uint64_t instance) const
{
    for (auto& i : instances)
        if (i.owner == instance)
            return findTrack (i.track);
    return nullptr;
}

bool ClashMonitor::isLastInChain (uint64_t instance) const
{
    const Instance* own = nullptr;
    for (auto& i : instances)
        if (i.owner == instance)
            own = &i;
    return own != nullptr && std::none_of (instances.begin(), instances.end(), [own] (const Instance& i)
                                           { return i.track == own->track && i.laterThanPeers > own->laterThanPeers; });
}

std::vector<uint64_t> ClashMonitor::getChain (TrackId track) const
{
    std::vector<const Instance*> chain;
    for (auto& i : instances)
        if (i.track == track)
            chain.push_back (&i);
    std::sort (chain.begin(), chain.end(), [] (auto* a, auto* b)
               { return std::tie (a->chainPosition, a->owner) < std::tie (b->chainPosition, b->owner); });
    std::vector<uint64_t> ids;
    for (auto* i : chain)
        ids.push_back (i->owner);
    return ids;
}

PluginKind ClashMonitor::getKindOf (uint64_t instance) const
{
    for (auto& i : instances)
        if (i.owner == instance)
            return (PluginKind) i.info.kind;
    return {};
}

const ClashMonitor::Bands* ClashMonitor::getLevelsOf (uint64_t instance) const
{
    for (auto& i : instances)
        if (i.owner == instance)
            return &i.spectrum.peakDb;
    return nullptr;
}

void ClashMonitor::update()
{
    const auto now = nowMs();
    memory->get().lastWatchedMs.store (now, std::memory_order_relaxed);

    // After a pause (window hidden, computer asleep) don't count the gap
    const float dt = juce::jlimit (0.0f, 0.2f, (float) (now - lastUpdateMs) / 1000.0f);
    lastUpdateMs = now;

    readSlots (now);
    groupTracks (dt);

    // The own track is compared on every update, all others 5 times a second
    const bool full = now - lastFullMs >= 200;
    comparePairs (dt, true);
    if (full)
    {
        comparePairs (juce::jlimit (0.0f, 0.5f, (float) (now - lastFullMs) / 1000.0f), false);
        lastFullMs = now;
        rankClashes();
    }
}

void ClashMonitor::readSlots (int64_t now)
{
    for (auto& i : instances)
        i.seen = false;

    const auto process = LinkMemory::currentProcessId();
    auto& slots = memory->get().slots;

    for (int s = 0; s < kMaxSlots; ++s)
    {
        auto& slot = slots[(size_t) s];
        const auto owner = slot.owner.load();
        if (owner == 0 || slot.processId.load() != process || now - slot.heartbeatMs.load() > kStaleMs)
            continue;

        auto it = std::find_if (instances.begin(), instances.end(),
                                [owner] (const Instance& i) { return i.owner == owner; });
        if (it == instances.end())
        {
            Instance fresh;
            fresh.owner = owner;
            fresh.spectrum.db.fill (kFloorDb);
            fresh.spectrum.peakDb.fill (kFloorDb);
            if (! slot.info.read (fresh.info))
                continue;   // next time
            instances.push_back (fresh);
            it = std::prev (instances.end());
        }

        it->slot = s;
        it->seen = true;
        slot.info.read (it->info);
        slot.spectrum.read (it->spectrum);
        it->processedUs = slot.processedUs.load();
    }

    instances.erase (std::remove_if (instances.begin(), instances.end(),
                                     [] (const Instance& i) { return ! i.seen; }),
                     instances.end());
}

void ClashMonitor::groupTracks (float dt)
{
    // 1. Put instances into tracks. A track keeps its id while any of its
    //    instances stays, so a rename does not lose its history.
    std::vector<Track> next;
    std::map<TrackId, std::vector<Instance*>> members;

    const auto sameTrack = [] (const Instance& a, const Instance& b)
    {
        const auto nameA = text (a.info.hostName), nameB = text (b.info.hostName);
        if (nameA.isEmpty() || nameA != nameB)
            return false;
        return a.info.colourARGB == 0 || b.info.colourARGB == 0 || a.info.colourARGB == b.info.colourARGB;
    };

    std::vector<std::vector<Instance*>> groups;
    for (auto& i : instances)
    {
        auto g = std::find_if (groups.begin(), groups.end(),
                               [&] (const std::vector<Instance*>& group) { return sameTrack (*group.front(), i); });
        if (g == groups.end())
            groups.push_back ({ &i });
        else
            g->push_back (&i);
    }

    for (auto& group : groups)
    {
        TrackId id = 0;
        for (auto* i : group)
            if (i->track != 0 && members.count (i->track) == 0)
                id = id == 0 ? i->track : juce::jmin (id, i->track);
        if (id == 0)
            id = nextId++;
        for (auto* i : group)
            i->track = id;
        members[id] = group;
    }

    // 2. Describe each track.
    for (auto& [id, group] : members)
    {
        // Within a track, plugins run one after the other, then wait for the
        // next block. So whoever processed most recently is usually the last
        // in the chain; voting over time removes the unlucky readings.
        Instance* speaker = group.front();
        if (group.size() > 1)
        {
            auto* latest = *std::max_element (group.begin(), group.end(), [] (auto* a, auto* b)
                                              { return a->processedUs < b->processedUs; });
            for (auto* i : group)
                i->laterThanPeers += 0.05f * ((i == latest ? 1.0f : 0.0f) - i->laterThanPeers);
            speaker = *std::max_element (group.begin(), group.end(), [] (auto* a, auto* b)
                                         { return a->laterThanPeers < b->laterThanPeers; });

            // The same vote for every place. Without playback nothing is learnt.
            auto order = group;
            std::stable_sort (order.begin(), order.end(), [] (auto* a, auto* b) { return a->processedUs < b->processedUs; });
            if (order.front()->processedUs != order.back()->processedUs)
                for (size_t place = 0; place < order.size(); ++place)
                {
                    auto& position = order[place]->chainPosition;
                    position = position < 0.0f ? (float) place : position + 0.05f * ((float) place - position);
                }
        }

        Track t;
        if (auto* old = findTrack (id))
        {
            t.levelsDb = old->levelsDb;
            t.displayDb = old->displayDb;
        }
        else
        {
            t.levelsDb.fill (kFloorDb);
            t.displayDb.fill (kFloorDb);
        }

        t.id = id;
        t.numInstances = (int) group.size();
        for (auto* i : group)
        {
            t.isSelf = t.isSelf || i->owner == selfId;
            t.acceptsCuts = t.acceptsCuts || i->info.acceptsCuts != 0;
            if (t.name.isEmpty())
                t.name = text (i->info.customName);
            if (t.role == Role::automatic)
                t.role = (Role) juce::jmin (i->info.role, (uint32_t) Role::ignore);
            t.hostIndex = juce::jmax (t.hostIndex, (int) i->info.hostIndex);
            if (t.colour.isTransparent() && i->info.colourARGB != 0)
                t.colour = juce::Colour (i->info.colourARGB);
        }
        if (t.name.isEmpty())
            t.name = text (group.front()->info.hostName);
        if (t.name.isEmpty())
            t.name = "Track " + juce::String (id);

        t.ignored = t.role == Role::ignore || (t.role == Role::automatic && looksLikeBus (t.name));

        // Fast up, slower down, like the analysers
        const float up = 1.0f - std::exp (-dt / 0.03f), down = 1.0f - std::exp (-dt / 0.3f);
        const auto follow = [up, down] (Bands& levels, const Bands& targets)
        {
            for (size_t b = 0; b < levels.size(); ++b)
                levels[b] += (targets[b] > levels[b] ? up : down) * (targets[b] - levels[b]);
        };
        follow (t.levelsDb, speaker->spectrum.db);
        follow (t.displayDb, speaker->spectrum.peakDb);
        next.push_back (std::move (t));
    }

    std::sort (next.begin(), next.end(), [] (const Track& a, const Track& b)
    {
        if (a.isSelf != b.isSelf)
            return a.isSelf;
        const int order = a.name.compareNatural (b.name);
        return order != 0 ? order < 0 : a.id < b.id;
    });
    tracks = std::move (next);

    // 3. Forget tracks that left.
    const auto gone = [this] (TrackId id) { return findTrack (id) == nullptr; };
    std::erase_if (pairs, [&] (const auto& p) { return gone (p.first.first) || gone (p.first.second); });
    if (reference != 0 && gone (reference))
        reference = 0;
}

ClashMonitor::Pair& ClashMonitor::pairFor (TrackId a, TrackId b)
{
    return pairs[{ juce::jmin (a, b), juce::jmax (a, b) }];
}

void ClashMonitor::comparePairs (float dt, bool ownOnly)
{
    std::vector<ClashDetector::Profile> profiles (tracks.size());
    std::vector<bool> ready (tracks.size(), false);
    const auto profile = [&] (size_t i) -> const ClashDetector::Profile&
    {
        if (! ready[i])
            profiles[i] = ClashDetector::makeProfile (tracks[i].levelsDb);
        ready[i] = true;
        return profiles[i];
    };

    if (ownOnly)
        ownClash.fill (0.0f);

    for (size_t i = 0; i < tracks.size(); ++i)
        for (size_t j = i + 1; j < tracks.size(); ++j)
        {
            const auto& a = tracks[i];
            const auto& b = tracks[j];
            if (a.ignored || b.ignored || a.isSelf != ownOnly)   // the own track is always first
                continue;

            auto& pair = pairFor (a.id, b.id);
            const auto& pa = profile (i);
            const auto& pb = profile (j);
            const int lead = priority (effectiveRole (a)) - priority (effectiveRole (b));
            const auto now = ClashDetector::compare (pa, pb, lead > 0 ? ClashDetector::Priority::firstLeads
                                                             : lead < 0 ? ClashDetector::Priority::secondLeads
                                                                        : ClashDetector::Priority::equal);

            // A pause in either track says nothing about how they clash when
            // both play, so the lasting value only moves while both do.
            const bool both = pa.audible && pb.audible;
            const float recent = 1.0f - std::exp (-dt / kRecentSeconds);
            const float lasting = both ? 1.0f - std::exp (-dt / kLastingSeconds) : 0.0f;
            const auto& lower = a.id < b.id ? pa : pb;
            const auto& upper = a.id < b.id ? pb : pa;

            for (size_t k = 0; k < now.size(); ++k)
            {
                pair.recent[k] += recent * (now[k] - pair.recent[k]);
                pair.lasting[k] += lasting * (now[k] - pair.lasting[k]);
                pair.importanceA[k] += lasting * (lower.importance[k] - pair.importanceA[k]);
                pair.importanceB[k] += lasting * (upper.importance[k] - pair.importanceB[k]);

                if (ownOnly && (reference == 0 || reference == b.id))
                    ownClash[k] = juce::jmax (ownClash[k], pair.recent[k]);
            }
        }
}

void ClashMonitor::rankClashes()
{
    clashes.clear();
    const float octavesPerBand = std::log2 (kMaxHz / kMinHz) / (float) (kNumBands - 1);

    for (auto& [ids, pair] : pairs)
    {
        const auto* a = findTrack (ids.first);
        const auto* b = findTrack (ids.second);
        if (a == nullptr || b == nullptr || a->ignored || b->ignored)
            continue;

        const auto& level = pair.lasting;
        for (int k = 0; k < kNumBands;)
        {
            if (level[(size_t) k] < kListThreshold)
            {
                ++k;
                continue;
            }

            // One entry per separate region above the threshold. The region is
            // trimmed to where it reaches half its peak, so that a cut lands
            // on the problem and not on its skirts.
            int end = k, peak = k;
            for (; end < kNumBands && level[(size_t) end] >= kListThreshold; ++end)
                if (level[(size_t) end] > level[(size_t) peak])
                    peak = end;

            const float half = 0.5f * level[(size_t) peak];
            int lo = peak, hi = peak;
            while (lo > k && level[(size_t) (lo - 1)] >= half) --lo;
            while (hi < end - 1 && level[(size_t) (hi + 1)] >= half) ++hi;

            float sum = 0.0f, centre = 0.0f, needA = 0.0f, needB = 0.0f;
            for (int i = lo; i <= hi; ++i)
            {
                const float w = level[(size_t) i];
                sum += w;
                centre += w * (float) i;
                needA += w * pair.importanceA[(size_t) i];
                needB += w * pair.importanceB[(size_t) i];
            }
            centre /= sum;

            const float octaves = octavesPerBand * (float) (hi - lo + 1);
            Clash c;
            c.trackA = ids.first;
            c.trackB = ids.second;
            c.hz = bandToHz (centre);
            c.lowHz = bandToHz ((float) lo - 0.5f);
            c.highHz = bandToHz ((float) hi + 0.5f);
            c.score = level[(size_t) peak] * (0.6f + 0.4f * juce::jmin (1.0f, octaves / 0.5f));

            const int priorityA = priority (effectiveRole (*a)), priorityB = priority (effectiveRole (*b));
            const bool aGivesWay = priorityA != priorityB ? priorityA < priorityB : needA < needB;
            c.giveWay = aGivesWay ? ids.first : ids.second;

            // Moderate on purpose: 2 to 6 dB, about as wide as the clash.
            const float width = juce::jlimit (0.25f, 1.5f, octaves);
            c.cut.hz = c.hz;
            c.cut.q = 1.0f / (std::pow (2.0f, width / 2.0f) - std::pow (2.0f, -width / 2.0f));
            c.cut.gainDb = -0.5f * std::round (2.0f * (2.0f + 4.0f * juce::jmin (1.0f, c.score)));
            clashes.push_back (c);
            k = end;
        }
    }

    std::sort (clashes.begin(), clashes.end(), [] (const Clash& x, const Clash& y) { return x.score > y.score; });
    if ((int) clashes.size() > kMaxClashes)
        clashes.resize ((size_t) kMaxClashes);
}

bool ClashMonitor::getReferenceLevels (Bands& out) const
{
    out.fill (kFloorDb);
    bool any = false;
    for (auto& t : tracks)
    {
        if (t.isSelf || (reference != 0 ? t.id != reference : t.ignored))
            continue;
        any = true;
        for (size_t k = 0; k < out.size(); ++k)
            out[k] = juce::jmax (out[k], t.displayDb[k]);
    }
    return any;
}

bool ClashMonitor::sendCut (TrackId id, const CutRequest& cut)
{
    // Prefer the last plugin in the chain, if it takes cuts at all
    const Instance* target = nullptr;
    for (auto& i : instances)
        if (i.track == id && i.info.acceptsCuts != 0
            && (target == nullptr || i.laterThanPeers > target->laterThanPeers))
            target = &i;
    if (target == nullptr)
        return false;

    Request request;
    request.type = Request::cut;
    request.cutToMake = cut;
    return send (*target, request);
}

void ClashMonitor::sendRole (TrackId id, Role role)
{
    // All instances on the track, so that they never disagree
    Request request;
    request.type = Request::setRole;
    request.role = (uint32_t) role;
    for (auto& i : instances)
        if (i.track == id)
            send (i, request);
}

bool ClashMonitor::send (const Instance& target, const Request& request)
{
    auto& slot = memory->get().slots[(size_t) target.slot];
    uint32_t idle = 0;
    if (slot.owner.load() != target.owner || ! slot.requestState.compare_exchange_strong (idle, 1))
        return false;   // gone, or still busy with the previous request
    slot.request.write (request);
    slot.requestState.store (2, std::memory_order_release);
    return true;
}

void ClashMonitor::forgetPair (TrackId a, TrackId b)
{
    pairs.erase ({ juce::jmin (a, b), juce::jmax (a, b) });
    std::erase_if (clashes, [=] (const Clash& c)
                   { return (c.trackA == a && c.trackB == b) || (c.trackA == b && c.trackB == a); });
}

} // namespace pfs
