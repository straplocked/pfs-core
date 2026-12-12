/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

namespace pfs
{

/**
 * @brief Linear-phase oversampler, 1x up to 2^MaxFactorIndex.
 *
 * Every factor's filters are built in prepare(), so switching factor at run
 * time never allocates. Uses JUCE half-band equiripple FIR stages at maximum
 * quality with integer latency, so plugin delay compensation and dry-path
 * alignment are exact.
 *
 * Factor index: 0 = 1x, 1 = 2x, 2 = 4x, 3 = 8x, 4 = 16x, 5 = 32x.
 */
template <int MaxFactorIndex>
class Oversampler
{
public:
    static constexpr int kMaxFactorIndex = MaxFactorIndex;
    static_assert (kMaxFactorIndex >= 1 && kMaxFactorIndex <= 6);

    Oversampler() = default;

    /** Message thread / prepareToPlay only: allocates every stage. */
    void prepare (double sampleRate, int maxBlockSize, int numChannels)
    {
        baseSampleRate = sampleRate;

        for (int idx = 1; idx <= kMaxFactorIndex; ++idx)
        {
            auto os = std::make_unique<juce::dsp::Oversampling<float>> (
                (size_t) std::max (1, numChannels), (size_t) idx,
                juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple,
                true,    // maximum quality
                true);   // integer latency (exact PDC / dry alignment)
            os->initProcessing ((size_t) std::max (1, maxBlockSize));
            stages[(size_t) idx] = std::move (os);
        }

        const int idx = factorIndex;
        factorIndex = -1;
        setFactor (idx);
        reset();
    }

    void reset()
    {
        for (auto& os : stages)
            if (os != nullptr)
                os->reset();
    }

    /** Real-time safe. Resets the newly selected stage so it starts from silence. */
    void setFactor (int idx)
    {
        idx = std::clamp (idx, 0, kMaxFactorIndex);
        if (idx == factorIndex)
            return;

        factorIndex = idx;
        factor = 1 << idx;
        active = idx == 0 ? nullptr : stages[(size_t) idx].get();

        if (active != nullptr)
            active->reset();
    }

    juce::dsp::AudioBlock<float> upsample (const juce::dsp::AudioBlock<float>& block)
    {
        if (active == nullptr)
            return block;
        return active->processSamplesUp (block);
    }

    juce::dsp::AudioBlock<float> upsample (juce::AudioBuffer<float>& buffer)
    {
        return upsample (juce::dsp::AudioBlock<float> (buffer));
    }

    void downsample (juce::dsp::AudioBlock<float>& block)
    {
        if (active != nullptr)
            active->processSamplesDown (block);
    }

    void downsample (juce::AudioBuffer<float>& buffer)
    {
        juce::dsp::AudioBlock<float> block (buffer);
        downsample (block);
    }

    int getLatencySamples() const
    {
        return active == nullptr ? 0 : (int) std::lround (active->getLatencyInSamples());
    }

    int getMaxLatencySamples() const
    {
        int m = 0;
        for (auto& os : stages)
            if (os != nullptr)
                m = std::max (m, (int) std::lround (os->getLatencyInSamples()));
        return m;
    }

    double getUpsampledRate() const { return baseSampleRate * factor; }
    int getFactor() const { return factor; }
    int getFactorIndex() const { return factorIndex; }

private:
    std::array<std::unique_ptr<juce::dsp::Oversampling<float>>, kMaxFactorIndex + 1> stages;
    juce::dsp::Oversampling<float>* active = nullptr;
    int factor = 1;
    int factorIndex = 0;
    double baseSampleRate = 44100.0;
};

} // namespace pfs
