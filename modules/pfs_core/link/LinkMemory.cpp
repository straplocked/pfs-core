/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "LinkMemory.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#else
 #include <fcntl.h>
 #include <sys/mman.h>
 #include <sys/stat.h>
 #include <unistd.h>
#endif

// Change the number whenever Block changes, so that old and new plugin builds
// in one session ignore each other instead of misreading each other.
#define PFS_LINK_LAYOUT "1"

namespace pfs::link
{

static Block& privateBlock()
{
    static Block block {};
    return block;
}

#if JUCE_WINDOWS

LinkMemory::LinkMemory()
{
    handle = CreateFileMappingA (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                 (DWORD) sizeof (Block), "Local\\pfs-link-" PFS_LINK_LAYOUT);
    if (handle != nullptr)
        block = static_cast<Block*> (MapViewOfFile (handle, FILE_MAP_ALL_ACCESS, 0, 0, sizeof (Block)));

    shared = block != nullptr;
    if (! shared)
        block = &privateBlock();
}

LinkMemory::~LinkMemory()
{
    if (shared)
        UnmapViewOfFile (block);
    if (handle != nullptr)
        CloseHandle (handle);
}

uint32_t LinkMemory::currentProcessId() { return (uint32_t) GetCurrentProcessId(); }

#else

LinkMemory::LinkMemory()
{
    // macOS allows 31 characters
    const auto name = "/pfs-link-" PFS_LINK_LAYOUT "-" + juce::String ((juce::int64) getuid());

    const int file = shm_open (name.toRawUTF8(), O_CREAT | O_RDWR, S_IRUSR | S_IWUSR);
    if (file >= 0)
    {
        struct stat status {};

        // macOS only lets a block be sized once, so whoever comes second gets
        // an error here and then finds the size already right.
        if (fstat (file, &status) == 0 && status.st_size < (off_t) sizeof (Block))
        {
            const auto ignored = ftruncate (file, (off_t) sizeof (Block));
            juce::ignoreUnused (ignored);
        }

        if (fstat (file, &status) == 0 && status.st_uid == getuid() && status.st_size >= (off_t) sizeof (Block))
        {
            void* mapped = mmap (nullptr, sizeof (Block), PROT_READ | PROT_WRITE, MAP_SHARED, file, 0);
            if (mapped != MAP_FAILED)
                block = static_cast<Block*> (mapped);
        }
        close (file);
    }

    shared = block != nullptr;
    if (! shared)
        block = &privateBlock();
}

LinkMemory::~LinkMemory()
{
    // The name is left in place on purpose: other instances may still use it.
    if (shared)
        munmap (block, sizeof (Block));
}

uint32_t LinkMemory::currentProcessId() { return (uint32_t) getpid(); }

#endif

} // namespace pfs::link
