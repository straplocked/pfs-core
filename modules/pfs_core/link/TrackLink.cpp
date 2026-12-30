/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "TrackLink.h"

namespace pfs
{

using namespace link;

//==============================================================================
/** One background thread per plugin binary, shared by all its instances. */
class TrackLink::Worker : private juce::Thread
{
public:
    // Not low priority: macOS then stretches the 50 ms wait to about 170 ms.
    // The work itself is tiny, and none of it is done while no window is open.
    Worker() : juce::Thread ("Track link") { startThread (juce::Thread::Priority::normal); }
    ~Worker() override { stopThread (2000); }

    void add (TrackLink* l)
    {
        const std::lock_guard lock (listLock);
        links.push_back (l);
    }

    /** Once this returns, the worker no longer touches the instance. */
    void remove (TrackLink* l)
    {
        const std::lock_guard lock (listLock);
        links.erase (std::remove (links.begin(), links.end(), l), links.end());
    }

private:
    void run() override
    {
        while (! threadShouldExit())
        {
            {
                const std::lock_guard lock (listLock);
                for (auto* l : links)
                    l->service();
            }
            wait (50);
        }
    }

    std::mutex listLock;
    std::vector<TrackLink*> links;
};

//==============================================================================
/** Hands requests to the message thread. Shared with the pending callbacks, so
 *  a request that arrives while the plugin is being removed goes nowhere. */
struct TrackLink::Inbox
{
    // Message thread only
    std::function<void (const CutRequest&)> makeCut;
    std::function<void()> changed;
};

static uint64_t makeId()
{
    uint64_t v = 0;
    while (v == 0)
        v = (uint64_t) juce::Uuid().hash();
    return v;
}

//==============================================================================
TrackLink::TrackLink (PluginKind k)
    : kind (k), id (makeId()), inbox (std::make_shared<Inbox>()),
      ringL ((size_t) kRingSize), ringR ((size_t) kRingSize)
{
    worker->add (this);
}

TrackLink::~TrackLink()
{
    worker->remove (this);

    inbox->makeCut = nullptr;
    inbox->changed = nullptr;

    if (slotIndex >= 0)
    {
        auto expected = id;
        memory->get().slots[(size_t) slotIndex].owner.compare_exchange_strong (expected, 0);
    }
}

void TrackLink::prepare (double sampleRate) { currentRate.store (sampleRate); }

void TrackLink::pushOutput (const juce::AudioBuffer<float>& buffer) noexcept
{
    const int numSamples = buffer.getNumSamples();
    const int numChannels = buffer.getNumChannels();
    if (numSamples == 0 || numChannels == 0)
        return;

    const auto now = nowUs();
    processedUs.store (now, std::memory_order_relaxed);

    if (now / 1000 - memory->get().lastWatchedMs.load (std::memory_order_relaxed) > 2000)
        return;

    const float* l = buffer.getReadPointer (0);
    const float* r = buffer.getReadPointer (numChannels > 1 ? 1 : 0);
    auto pos = writePosition.load (std::memory_order_relaxed);

    for (int i = 0; i < numSamples; ++i, ++pos)
    {
        ringL[pos % (uint32_t) kRingSize].store (l[i], std::memory_order_relaxed);
        ringR[pos % (uint32_t) kRingSize].store (r[i], std::memory_order_relaxed);
    }
    writePosition.store (pos, std::memory_order_release);
}

//==============================================================================
void TrackLink::setTrackProperties (const juce::AudioProcessor::TrackProperties& p)
{
    const std::lock_guard lock (infoLock);
    if (p.name.has_value())
        hostName = p.name->trim();
    if (p.colourARGB.has_value())
        colourARGB = *p.colourARGB | 0xff000000u;
    infoChanged = true;
}

void TrackLink::setCustomName (const juce::String& name)
{
    const std::lock_guard lock (infoLock);
    customName = name.trim();
    infoChanged = true;
}

juce::String TrackLink::getCustomName() const
{
    const std::lock_guard lock (infoLock);
    return customName;
}

juce::String TrackLink::getTrackName() const
{
    const std::lock_guard lock (infoLock);
    return customName.isNotEmpty() ? customName : hostName;
}

void TrackLink::setRole (Role r)
{
    const std::lock_guard lock (infoLock);
    role = r;
    infoChanged = true;
}

Role TrackLink::getRole() const
{
    const std::lock_guard lock (infoLock);
    return role;
}

void TrackLink::setCutHandler (std::function<void (const CutRequest&)> handler)
{
    inbox->makeCut = std::move (handler);
    const std::lock_guard lock (infoLock);
    acceptsCuts = inbox->makeCut != nullptr;
    infoChanged = true;
}

void TrackLink::setChangeHandler (std::function<void()> handler) { inbox->changed = std::move (handler); }

void TrackLink::setHostIndex (int index)
{
    const std::lock_guard lock (infoLock);
    if (std::exchange (hostIndex, index) != index)
        infoChanged = true;
}

juce::ValueTree TrackLink::toValueTree() const
{
    const std::lock_guard lock (infoLock);
    juce::ValueTree tree (stateType);
    tree.setProperty ("role", (int) role, nullptr);
    tree.setProperty ("name", customName, nullptr);
    tree.setProperty ("onGraph", shownOnGraph.load(), nullptr);
    if (overview.open)
        tree.setProperty ("allOpen", true, nullptr);
    if (overview.size != Overview().size)
        tree.setProperty ("allSize", overview.size, nullptr);
    if (! overview.pinned.isEmpty())
        tree.setProperty ("allPinned", overview.pinned.joinIntoString ("\n"), nullptr);
    return tree;
}

void TrackLink::fromValueTree (const juce::ValueTree& tree)
{
    const std::lock_guard lock (infoLock);
    role = (Role) juce::jlimit (0, (int) Role::ignore, (int) tree.getProperty ("role", 0));
    customName = tree.getProperty ("name", juce::String()).toString();
    shownOnGraph.store ((bool) tree.getProperty ("onGraph", false));
    overview.open = tree.getProperty ("allOpen", false);
    overview.size = tree.getProperty ("allSize", Overview().size);
    overview.pinned = juce::StringArray::fromLines (tree.getProperty ("allPinned", juce::String()).toString());
    overview.pinned.removeEmptyStrings();
    infoChanged = true;
}

//==============================================================================
bool TrackLink::ensureSlot (int64_t now)
{
    auto& slots = memory->get().slots;

    if (slotIndex >= 0 && slots[(size_t) slotIndex].owner.load() == id)
        return true;

    slotIndex = -1;
    for (int i = 0; i < kMaxSlots; ++i)
    {
        auto& slot = slots[(size_t) i];
        auto current = slot.owner.load();
        if (current != 0 && std::abs (now - slot.heartbeatMs.load()) < kStaleMs)
            continue;
        if (! slot.owner.compare_exchange_strong (current, id))
            continue;

        // Readers skip slots without a process id, so it goes in last.
        slot.processId.store (0);
        slot.heartbeatMs.store (now);
        slot.processedUs.store (0);
        slot.requestState.store (0);
        SlotSpectrum silent;
        silent.db.fill (kFloorDb);
        silent.peakDb.fill (kFloorDb);
        slot.spectrum.write (silent);
        publishInfo (slot);
        slot.processId.store (LinkMemory::currentProcessId());
        slotIndex = i;
        return true;
    }
    return false;   // all taken: this instance simply isn't seen
}

void TrackLink::publishInfo (Slot& slot)
{
    const std::lock_guard lock (infoLock);
    SlotInfo info;
    info.kind = (uint32_t) kind;
    info.role = (uint32_t) role;
    info.colourARGB = colourARGB;
    info.acceptsCuts = acceptsCuts ? 1u : 0u;
    info.hostIndex = hostIndex;
    // copyToUTF8 cuts at a character boundary and always terminates
    hostName.copyToUTF8 (info.hostName.data(), info.hostName.size());
    customName.copyToUTF8 (info.customName.data(), info.customName.size());
    slot.info.write (info);
    infoChanged = false;
}

void TrackLink::service()
{
    const auto now = nowMs();
    if (! ensureSlot (now))
        return;

    auto& slot = memory->get().slots[(size_t) slotIndex];
    slot.heartbeatMs.store (now);
    slot.processedUs.store (processedUs.load (std::memory_order_relaxed));

    bool changed;
    {
        const std::lock_guard lock (infoLock);
        changed = infoChanged;
    }
    if (changed)
        publishInfo (slot);

    if (slot.requestState.load (std::memory_order_acquire) == 2)
    {
        Request request;
        const bool ok = slot.request.read (request);
        slot.requestState.store (0, std::memory_order_release);

        if (ok && request.type == Request::setRole)
        {
            setRole ((Role) juce::jmin (request.role, (uint32_t) Role::ignore));
            juce::MessageManager::callAsync ([box = inbox]
            {
                if (box->changed)
                    box->changed();
            });
        }
        else if (ok && request.type == Request::cut)
        {
            juce::MessageManager::callAsync ([box = inbox, cut = request.cutToMake]
            {
                if (box->makeCut)
                    box->makeCut (cut);
            });
        }
    }

    if (now - memory->get().lastWatchedMs.load (std::memory_order_relaxed) <= 2000)
        analyse (slot);
}

void TrackLink::analyse (Slot& slot)
{
    const double rate = currentRate.load();
    if (rate <= 0.0)
        return;

    if (! juce::exactlyEqual (rate, plannedRate))
    {
        // About 12 Hz per FFT bin at every sample rate
        plannedRate = rate;
        const int order = rate < 50000.0 ? 12 : rate < 100000.0 ? 13 : kMaxOrder;
        fft = std::make_unique<juce::dsp::FFT> (order);
        const auto size = (size_t) fft->getSize();
        window.resize (size);
        juce::dsp::WindowingFunction<float>::fillWindowingTables (
            window.data(), size, juce::dsp::WindowingFunction<float>::hann, false);
        timeData.resize (size);
        freqData.resize (size);
        power.resize (size / 2 + 1);
    }

    SlotSpectrum out;
    const auto position = writePosition.load (std::memory_order_acquire);
    if (position == lastPosition)
    {
        // The host stopped calling: show silence rather than the last note.
        if (++idleTicks == 6)
        {
            out.db.fill (kFloorDb);
            out.peakDb.fill (kFloorDb);
            slot.spectrum.write (out);
        }
        return;
    }
    lastPosition = position;
    idleTicks = 0;

    // Left goes in as the real part and right as the imaginary part: one
    // transform gives |L|^2 + |R|^2, so wide sounds count in full.
    const int size = fft->getSize();
    for (int i = 0; i < size; ++i)
    {
        const auto p = (position - (uint32_t) size + (uint32_t) i) % (uint32_t) kRingSize;
        const float w = window[(size_t) i];
        timeData[(size_t) i] = { w * ringL[p].load (std::memory_order_relaxed),
                                 w * ringR[p].load (std::memory_order_relaxed) };
    }
    fft->perform (timeData.data(), freqData.data(), false);

    // Scaled so that the bins of a sine add up to its mean square (average of
    // left and right). A Hann window's sum of squares is 3/8 of its length.
    const float scale = 1.0f / (2.0f * (float) size * (float) size * 0.375f);
    for (int k = 0; k <= size / 2; ++k)
        power[(size_t) k] = scale * (std::norm (freqData[(size_t) k])
                                     + std::norm (freqData[(size_t) ((size - k) % size)]));

    const float binHz = (float) rate / (float) size;
    for (int b = 0; b < kNumBands; ++b)
    {
        const float lo = bandToHz ((float) b - 0.5f) / binHz;
        const float hi = bandToHz ((float) b + 0.5f) / binHz;

        // Treat each bin as a flat strip one bin wide and add up the overlap.
        // This also covers bass bands that are narrower than one bin.
        float sum = 0.0f, strongest = 0.0f;
        for (int k = juce::roundToInt (lo); k <= juce::jmin (size / 2, juce::roundToInt (hi)); ++k)
        {
            sum += power[(size_t) k] * juce::jmax (0.0f, juce::jmin (hi, (float) k + 0.5f)
                                                         - juce::jmax (lo, (float) k - 0.5f));
            strongest = juce::jmax (strongest, power[(size_t) k]);
        }

        // Bass bands can be narrower than a bin: draw a line between the bins,
        // not stairs.
        if (hi - lo < 1.0f)
        {
            const float centre = bandToHz ((float) b) / binHz;
            const int k = juce::jlimit (0, size / 2 - 1, (int) centre);
            const auto level = [&] (int bin) { return std::log (power[(size_t) bin] + 1.0e-12f); };
            strongest = std::exp (juce::jmap (centre - (float) k, level (k), level (k + 1)));
        }

        const auto toDb = [] (float p)
        {
            const float db = p > 1.0e-12f ? 10.0f * std::log10 (p) : kFloorDb;
            return std::isfinite (db) ? juce::jlimit (kFloorDb, 40.0f, db) : kFloorDb;
        };
        out.db[(size_t) b] = toDb (sum);
        // With a Hann window, 3 times the top bin is a sine's amplitude squared
        out.peakDb[(size_t) b] = toDb (3.0f * strongest);
    }
    slot.spectrum.write (out);
}

} // namespace pfs
