/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "HostTrack.h"

namespace pfs
{

namespace
{
    // The two interfaces as they lie in memory, so that the VST3 SDK's headers
    // are not needed here. See ipslcontextinfo.h in JUCE for the originals.
   #if JUCE_WINDOWS
    #define PFS_COM __stdcall
   #else
    #define PFS_COM
   #endif

    struct Unknown
    {
        virtual int32_t PFS_COM queryInterface (const char* iid, void** result) = 0;
        virtual uint32_t PFS_COM addRef() = 0;
        virtual uint32_t PFS_COM release() = 0;
    };

    struct ContextInfoProvider : Unknown
    {
        virtual int32_t PFS_COM getContextInfoValue (int32_t& value, const char* id) = 0;
        virtual int32_t PFS_COM getContextInfoString (char16_t* text, int32_t maxLength, const char* id) = 0;
    };

    #undef PFS_COM

    std::array<char, 16> makeId (uint32_t a, uint32_t b, uint32_t c, uint32_t d)
    {
        const auto byte = [] (uint32_t v, int shift) { return (char) (uint8_t) (v >> shift); };
       #if JUCE_WINDOWS      // laid out like a GUID
        return { byte (a, 0), byte (a, 8), byte (a, 16), byte (a, 24), byte (b, 16), byte (b, 24), byte (b, 0), byte (b, 8),
                 byte (c, 24), byte (c, 16), byte (c, 8), byte (c, 0), byte (d, 24), byte (d, 16), byte (d, 8), byte (d, 0) };
       #else
        return { byte (a, 24), byte (a, 16), byte (a, 8), byte (a, 0), byte (b, 24), byte (b, 16), byte (b, 8), byte (b, 0),
                 byte (c, 24), byte (c, 16), byte (c, 8), byte (c, 0), byte (d, 24), byte (d, 16), byte (d, 8), byte (d, 0) };
       #endif
    }
}

HostTrack::~HostTrack() { setIComponentHandler (nullptr); }

void HostTrack::setIComponentHandler (Steinberg::FUnknown* handler)
{
    if (auto* old = static_cast<ContextInfoProvider*> (std::exchange (provider, nullptr)))
        old->release();
    if (handler == nullptr)
        return;

    void* found = nullptr;
    const auto id = makeId (0x483e61ea, 0x17994494, 0x8199a35a, 0xebb35e3c);
    if (reinterpret_cast<Unknown*> (handler)->queryInterface (id.data(), &found) == 0)
        provider = found;
}

int HostTrack::getIndex() const
{
    int32_t index = -1;
    if (auto* p = static_cast<ContextInfoProvider*> (provider))
        if (p->getContextInfoValue (index, "index") == 0 && index >= 0)
            return index;
    return -1;
}

} // namespace pfs
