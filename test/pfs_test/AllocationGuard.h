/*
 * pfs_test - shared conformance tests for the plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <new>

/**
 * Counts heap allocations and frees made by the current thread while a
 * ScopedAllocationCounter is alive. Audio code must make none.
 *
 *  - macOS: libmalloc's malloc_logger hook, sees everything.
 *  - Linux (glibc): wraps malloc/calloc/realloc/free, sees everything.
 *  - Elsewhere: not available, `isSupported()` is false and the check is skipped.
 *
 * The hooks are defined once per executable, in the one .cpp file that defines
 * PFS_TEST_IMPLEMENTATION before including pfs_test.h.
 */
namespace pfs::test
{
    namespace detail
    {
        inline thread_local int allocationWatchDepth = 0;
        inline thread_local int allocationCount = 0;

        inline void noteAllocation() noexcept
        {
            if (allocationWatchDepth > 0)
                ++allocationCount;
        }
    }

    class ScopedAllocationCounter
    {
    public:
        ScopedAllocationCounter() noexcept
        {
            if (detail::allocationWatchDepth++ == 0)
                detail::allocationCount = 0;
        }
        ~ScopedAllocationCounter() noexcept { --detail::allocationWatchDepth; }

        ScopedAllocationCounter (const ScopedAllocationCounter&) = delete;
        ScopedAllocationCounter& operator= (const ScopedAllocationCounter&) = delete;

        int getCount() const noexcept { return detail::allocationCount; }

        /** True when the hooks work here (checked by making an allocation). */
        static bool isSupported()
        {
            ScopedAllocationCounter counter;
            void* volatile p = std::malloc (32);
            std::free (p);
            return counter.getCount() > 0;
        }
    };
}

#if defined (PFS_TEST_IMPLEMENTATION)
 #if defined (__APPLE__)
  extern "C"
  {
      typedef void (malloc_logger_t) (uint32_t type, uintptr_t arg1, uintptr_t arg2,
                                      uintptr_t arg3, uintptr_t result, uint32_t framesToSkip);
      extern malloc_logger_t* malloc_logger;
  }

  namespace pfs::test::detail
  {
      inline void mallocLogger (uint32_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uint32_t) { noteAllocation(); }
      static const bool mallocLoggerInstalled = [] { malloc_logger = mallocLogger; return true; }();
  }
 #elif defined (__GLIBC__) && ! defined (__SANITIZE_ADDRESS__)
  extern "C"
  {
      void* __libc_malloc (size_t);
      void* __libc_calloc (size_t, size_t);
      void* __libc_realloc (void*, size_t);
      void  __libc_free (void*);

      void* malloc (size_t n) noexcept            { pfs::test::detail::noteAllocation(); return __libc_malloc (n); }
      void* calloc (size_t n, size_t s) noexcept  { pfs::test::detail::noteAllocation(); return __libc_calloc (n, s); }
      void* realloc (void* p, size_t n) noexcept  { pfs::test::detail::noteAllocation(); return __libc_realloc (p, n); }
      void  free (void* p) noexcept               { if (p != nullptr) pfs::test::detail::noteAllocation(); __libc_free (p); }
  }
 #endif
#endif
