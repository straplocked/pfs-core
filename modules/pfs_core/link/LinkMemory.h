/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

/**
 * @file LinkMemory.h
 * @brief The shared memory that lets plugin instances on different tracks see
 *        each other.
 *
 * Every plugin, and every format of it (VST3, AU, CLAP), is its own binary with
 * its own static variables, so instances meet in a small block of named shared
 * memory instead. There is one block per user; an instance only looks at slots
 * owned by its own process, so two hosts running side by side stay apart.
 *
 * Nothing here locks. Each slot has one writer; readers use a sequence lock and
 * simply keep their previous copy when they catch a slot mid-write. A crashed
 * host leaves slots behind, which are reused once their heartbeat is old.
 */

#include <juce_core/juce_core.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace pfs::link
{

/** Display points per spectrum, spaced evenly on a log scale. */
inline constexpr int kNumBands = 96;
inline constexpr float kMinHz = 20.0f;
inline constexpr float kMaxHz = 20000.0f;
inline constexpr float kFloorDb = -120.0f;

inline constexpr int kMaxSlots = 128;
inline constexpr int64_t kStaleMs = 5000;

inline float bandToHz (float band)
{
    return kMinHz * std::pow (kMaxHz / kMinHz, band / (float) (kNumBands - 1));
}

inline float hzToBand (float hz)
{
    return (float) (kNumBands - 1) * std::log (juce::jmax (1.0f, hz) / kMinHz) / std::log (kMaxHz / kMinHz);
}

/** A clock that all processes on the machine share. */
inline int64_t nowUs()
{
    using namespace std::chrono;
    return duration_cast<microseconds> (steady_clock::now().time_since_epoch()).count();
}

inline int64_t nowMs() { return nowUs() / 1000; }

enum class PluginKind : uint32_t { eq = 1, compressor, limiter, multiband, deesser, gate, reverb, delay, saturator };

/** Which track keeps its sound when two clash. */
enum class Role : uint32_t { automatic = 0, lead, support, background, ignore };

/** What an instance says about itself. Plain data: it is copied as bytes. */
struct SlotInfo
{
    uint32_t kind = 0;
    uint32_t role = 0;
    uint32_t colourARGB = 0;       // 0 = unknown
    uint32_t acceptsCuts = 0;
    int32_t hostIndex = -1;        // the track's place in the session, -1 = unknown
    // UTF-8, always terminated; empty = unknown
    std::array<char, 64> hostName {};
    std::array<char, 64> customName {};   // typed by the user
};

struct SlotSpectrum
{
    std::array<float, kNumBands> db {};       // energy per band: what the ear adds up
    std::array<float, kNumBands> peakDb {};   // strongest partial per band: what analysers draw
};

/** A suggested cut. */
struct CutRequest
{
    float hz = 1000.0f;
    float gainDb = -3.0f;
    float q = 1.0f;
};

/** What one instance can ask of another. */
struct Request
{
    enum Type : uint32_t { none = 0, cut, setRole };
    uint32_t type = none;
    uint32_t role = 0;
    CutRequest cutToMake;
};

/** A value with one writer and any number of readers, none of which wait. */
template <typename T>
class SeqLocked
{
    static_assert (std::is_trivially_copyable_v<T> && sizeof (T) % 4 == 0);
    static constexpr size_t kWords = sizeof (T) / 4;

public:
    void write (const T& value)
    {
        std::array<uint32_t, kWords> raw;
        std::memcpy (raw.data(), &value, sizeof (T));

        // A writer that died mid-write leaves an odd number: "| 1" recovers it.
        const auto s = sequence.load (std::memory_order_relaxed) | 1u;
        sequence.store (s, std::memory_order_relaxed);
        std::atomic_thread_fence (std::memory_order_release);
        for (size_t i = 0; i < kWords; ++i)
            words[i].store (raw[i], std::memory_order_relaxed);
        sequence.store (s + 1u, std::memory_order_release);
    }

    /** False if a write was in progress; `out` is then untouched. */
    bool read (T& out) const
    {
        for (int attempt = 0; attempt < 4; ++attempt)
        {
            const auto before = sequence.load (std::memory_order_acquire);
            if ((before & 1u) != 0)
                continue;

            std::array<uint32_t, kWords> raw;
            for (size_t i = 0; i < kWords; ++i)
                raw[i] = words[i].load (std::memory_order_relaxed);
            std::atomic_thread_fence (std::memory_order_acquire);

            if (sequence.load (std::memory_order_relaxed) == before)
            {
                std::memcpy (static_cast<void*> (&out), raw.data(), sizeof (T));
                return true;
            }
        }
        return false;
    }

private:
    std::atomic<uint32_t> sequence;
    std::array<std::atomic<uint32_t>, kWords> words;
};

struct Slot
{
    std::atomic<uint64_t> owner;        // 0 = free
    std::atomic<int64_t> heartbeatMs;
    std::atomic<int64_t> processedUs;   // when it last processed audio: gives the order within a track
    std::atomic<uint32_t> processId;
    std::atomic<uint32_t> requestState; // 0 = idle, 1 = being written, 2 = waiting to be read
    SeqLocked<SlotInfo> info;
    SeqLocked<SlotSpectrum> spectrum;
    SeqLocked<Request> request;
};

/** All-zero bytes are a valid empty block, which is how the OS hands it over. */
struct Block
{
    static constexpr const char* name = "pfs-link-2";
    std::atomic<int64_t> lastWatchedMs; // analysis only runs while somebody looks
    std::array<Slot, kMaxSlots> slots;
};

static_assert (std::atomic<uint64_t>::is_always_lock_free && std::atomic<int64_t>::is_always_lock_free
               && std::atomic<uint32_t>::is_always_lock_free, "shared memory needs lock-free atomics");

/** Named memory that all plugin binaries of one user share. It starts as zeros. */
class SharedMemory
{
public:
    /** @param name  up to 20 characters. Put a number in it and change that
     *               whenever the layout changes, so that old and new plugin
     *               builds in one session ignore each other. */
    SharedMemory (const char* name, size_t numBytes);
    ~SharedMemory();

    /** nullptr if the system refused (a sandboxed host, for example). */
    void* getData() const noexcept { return data; }

private:
    const size_t size;
    void* data = nullptr;
   #if JUCE_WINDOWS
    void* handle = nullptr;
   #endif

    JUCE_DECLARE_NON_COPYABLE (SharedMemory)
};

/** A `BlockType` in shared memory, whose all-zero bytes are a valid empty one.
 *  Without shared memory it falls back to memory private to this binary, so
 *  instances of the same plugin still see each other. Use through
 *  juce::SharedResourcePointer. `BlockType::name` is the name of the memory. */
template <typename BlockType>
class SharedBlock
{
public:
    SharedBlock() : memory (BlockType::name, sizeof (BlockType)) {}

    BlockType& get() noexcept
    {
        if (void* data = memory.getData())
            return *static_cast<BlockType*> (data);
        static BlockType fallback {};
        return fallback;
    }
    bool isShared() const noexcept { return memory.getData() != nullptr; }

private:
    SharedMemory memory;
    JUCE_DECLARE_NON_COPYABLE (SharedBlock)
};

class LinkMemory : public SharedBlock<Block>
{
public:
    static uint32_t currentProcessId();
};

} // namespace pfs::link
