/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "LinkMemory.h"

namespace pfs
{

/**
 * Decides where two tracks hide each other. Pure calculation: no shared memory
 * and no clock, so it can be tested with made-up spectra.
 *
 * It follows how masking works in the ear, simplified:
 *
 *  1. Each track's energy is spread to neighbouring frequencies the way the
 *     inner ear does, further upwards than downwards, and measured against the
 *     hearing threshold.
 *  2. For each band, "how much quieter does A seem while B plays?" comes from
 *     the partial loudness formula (E_a + E_b)^0.23 - E_b^0.23, with B counted
 *     6 dB down.
 *  3. If one track has priority, only its own loss counts. Between equals it
 *     is a clash when both lose: once one is clearly on top the fight is over,
 *     so turning either of them down makes the clash go away.
 *  4. A band only counts if it matters to both tracks: bass rumble far below a
 *     guitar's body is no loss, and is no clash with the bass.
 *
 * The result per band is 0 (no clash) to 1 (as bad as two equally loud tracks).
 */
class ClashDetector
{
public:
    using Bands = std::array<float, link::kNumBands>;

    /** One track's spectrum, prepared for comparing. */
    struct Profile
    {
        Bands energy {};      // spread, relative to the hearing threshold
        Bands compressed {};  // energy ^ 0.23
        Bands importance {};  // 0..1: how much this band matters to the track
        bool audible = false;
    };

    static Profile makeProfile (const Bands& levelsDb);

    enum class Priority { equal, firstLeads, secondLeads };

    /** Per band, how badly the two get in each other's way. */
    static Bands compare (const Profile& a, const Profile& b, Priority priority = Priority::equal);
};

} // namespace pfs
