/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

namespace pfs
{

enum class FilterType
{
    Bell = 0,
    LowShelf,
    HighShelf,
    HighPass,
    LowPass,
    Notch,
    BandPass,
    TiltShelf,
    FlatTilt
};

} // namespace pfs
