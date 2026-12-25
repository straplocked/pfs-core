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

namespace pfs::link
{

#if JUCE_WINDOWS

SharedMemory::SharedMemory (const char* name, size_t numBytes) : size (numBytes)
{
    const auto fullName = "Local\\" + juce::String (name);
    handle = CreateFileMappingA (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, (DWORD) size, fullName.toRawUTF8());
    if (handle != nullptr)
        data = MapViewOfFile (handle, FILE_MAP_ALL_ACCESS, 0, 0, size);
}

SharedMemory::~SharedMemory()
{
    if (data != nullptr)
        UnmapViewOfFile (data);
    if (handle != nullptr)
        CloseHandle (handle);
}

uint32_t LinkMemory::currentProcessId() { return (uint32_t) GetCurrentProcessId(); }

#else

SharedMemory::SharedMemory (const char* name, size_t numBytes) : size (numBytes)
{
    // macOS allows 31 characters
    const auto fullName = "/" + juce::String (name) + "-" + juce::String ((juce::int64) getuid());

    const int file = shm_open (fullName.toRawUTF8(), O_CREAT | O_RDWR, S_IRUSR | S_IWUSR);
    if (file < 0)
        return;

    struct stat status {};

    // macOS only lets a block be sized once, so whoever comes second gets
    // an error here and then finds the size already right.
    if (fstat (file, &status) == 0 && status.st_size < (off_t) size)
    {
        const auto ignored = ftruncate (file, (off_t) size);
        juce::ignoreUnused (ignored);
    }

    if (fstat (file, &status) == 0 && status.st_uid == getuid() && status.st_size >= (off_t) size)
    {
        void* mapped = mmap (nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, file, 0);
        if (mapped != MAP_FAILED)
            data = mapped;
    }
    close (file);
}

SharedMemory::~SharedMemory()
{
    // The name is left in place on purpose: other instances may still use it.
    if (data != nullptr)
        munmap (data, size);
}

uint32_t LinkMemory::currentProcessId() { return (uint32_t) getpid(); }

#endif

} // namespace pfs::link
