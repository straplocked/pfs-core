/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "ClashDetector.h"

namespace pfs
{

using namespace link;

namespace
{
    constexpr float kExponent = 0.23f;
    constexpr float kMaskerEfficiency = 0.25f;    // -6 dB
    constexpr float kFullScaleSpl = 100.0f;       // 0 dBFS taken as a loud monitoring level

    /** Everything that only depends on the band layout. */
    struct Tables
    {
        std::array<std::array<float, kNumBands>, kNumBands> spread {};   // [to][from]
        std::array<float, kNumBands> threshold {};                       // hearing threshold, dB SPL

        Tables()
        {
            std::array<float, kNumBands> bark {};
            for (int b = 0; b < kNumBands; ++b)
            {
                const float hz = bandToHz ((float) b);
                const float khz = hz / 1000.0f;
                bark[(size_t) b] = 13.0f * std::atan (0.76f * khz)
                                   + 3.5f * std::atan ((khz / 7.5f) * (khz / 7.5f));
                // Terhardt's approximation of the threshold in quiet
                threshold[(size_t) b] = 3.64f * std::pow (khz, -0.8f)
                                        - 6.5f * std::exp (-0.6f * (khz - 3.3f) * (khz - 3.3f))
                                        + 0.001f * khz * khz * khz * khz;
            }

            for (int to = 0; to < kNumBands; ++to)
                for (int from = 0; from < kNumBands; ++from)
                {
                    const float distance = bark[(size_t) to] - bark[(size_t) from];
                    const float db = distance >= 0.0f ? -15.0f * distance : 27.0f * distance;
                    spread[(size_t) to][(size_t) from] = std::pow (10.0f, db / 10.0f);
                }
        }
    };

    const Tables& tables()
    {
        static const Tables t;
        return t;
    }

    float ramp (float x, float zeroAt, float oneAt)
    {
        return juce::jlimit (0.0f, 1.0f, (x - zeroAt) / (oneAt - zeroAt));
    }
}

ClashDetector::Profile ClashDetector::makeProfile (const Bands& levelsDb)
{
    const auto& t = tables();
    Profile p;

    Bands power;
    for (int b = 0; b < kNumBands; ++b)
        power[(size_t) b] = levelsDb[(size_t) b] <= kFloorDb + 1.0f
                                ? 0.0f : std::pow (10.0f, (levelsDb[(size_t) b] + kFullScaleSpl) / 10.0f);

    Bands loudness;   // roughly phon: 0 at the hearing threshold, SPL at high levels
    for (int b = 0; b < kNumBands; ++b)
    {
        float e = 0.0f;
        for (int from = 0; from < kNumBands; ++from)
            e += power[(size_t) from] * t.spread[(size_t) b][(size_t) from];
        const float threshold = t.threshold[(size_t) b];
        const float spl = e > 1.0e-6f ? 10.0f * std::log10 (e) : -60.0f;

        p.energy[(size_t) b] = e * std::pow (10.0f, -threshold / 10.0f);
        p.compressed[(size_t) b] = std::pow (p.energy[(size_t) b], kExponent);
        // The ear is far less sensitive to quiet bass than to loud bass, so
        // the threshold's influence fades as the level rises.
        loudness[(size_t) b] = threshold < 100.0f ? 110.0f * (spl - threshold) / (110.0f - threshold) : 0.0f;
        p.audible = p.audible || loudness[(size_t) b] > 20.0f;
    }

    // Compare each band with the track's strongest ones, allowing 2.5 dB less
    // per octave of distance: the top end of an instrument is naturally weaker
    // and still matters, but string noise five octaves above a bass does not.
    const float slope = 2.5f * std::log2 (kMaxHz / kMinHz) / (float) (kNumBands - 1);
    Bands reference = loudness;
    for (int b = 1; b < kNumBands; ++b)
        reference[(size_t) b] = juce::jmax (reference[(size_t) b], reference[(size_t) (b - 1)] - slope);
    for (int b = kNumBands - 1; --b >= 0;)
        reference[(size_t) b] = juce::jmax (reference[(size_t) b], reference[(size_t) (b + 1)] - slope);

    for (int b = 0; b < kNumBands; ++b)
        p.importance[(size_t) b] = ramp (reference[(size_t) b] - loudness[(size_t) b], 18.0f, 6.0f)
                                   * ramp (loudness[(size_t) b], 15.0f, 30.0f);
    return p;
}

ClashDetector::Bands ClashDetector::compare (const Profile& a, const Profile& b, Priority priority)
{
    static const float maskerCompressed = std::pow (kMaskerEfficiency, kExponent);

    // How far `target` seems to drop, in dB, mapped to 0..1. The formula gives
    // 21 dB for equal levels, and 9 dB when the target is 12 dB louder.
    const auto severity = [] (const Profile& target, const Profile& masker, size_t i)
    {
        const float together = std::pow (target.energy[i] + kMaskerEfficiency * masker.energy[i], kExponent);
        const float left = juce::jmax (1.0e-6f, together - maskerCompressed * masker.compressed[i]);
        const float dropDb = -(10.0f / kExponent) * std::log10 (left / juce::jmax (1.0e-6f, target.compressed[i]));
        return ramp (dropDb, 9.0f, 21.0f);
    };

    Bands out {};
    if (! a.audible || ! b.audible)
        return out;

    for (size_t i = 0; i < out.size(); ++i)
    {
        const float both = a.importance[i] * b.importance[i];
        if (both <= 0.0f)
            continue;
        out[i] = both * (priority == Priority::firstLeads    ? severity (a, b, i)
                         : priority == Priority::secondLeads ? severity (b, a, i)
                         : juce::jmin (severity (a, b, i), severity (b, a, i)));
    }
    return out;
}

} // namespace pfs
