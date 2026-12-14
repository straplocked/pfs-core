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
#include <vector>

namespace pfs
{

/**
 * @brief Linear-phase oversampler, 1x up to 2^MaxFactorIndex.
 *
 * Every factor's filters are built in prepare(), so switching factor at run
 * time never allocates. Uses JUCE half-band equiripple FIR stages at maximum
 * quality. The latency is rounded *up* to a whole host sample by delaying the
 * oversampled signal by a whole number of fast-rate samples right after the
 * up-filter (so every Oversampler at the same factor, e.g. a sidechain one,
 * stays aligned), so plugin delay compensation and dry-path alignment are exact
 * at every frequency. (JUCE's own "integer latency" option uses a fractional
 * delay filter instead, which shifts the top octave in time at 4x and up.)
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
                true,     // maximum quality
                false);   // exact latency handled below, not by a fractional delay
            os->initProcessing ((size_t) std::max (1, maxBlockSize));

            const double rawLatency = os->getLatencyInSamples();
            const int whole = (int) std::ceil (rawLatency - 1.0e-6);
            const int fastDelay = (int) std::lround ((whole - rawLatency) * (double) (1 << idx));
            auto& d = alignDelays[(size_t) idx];
            d.latency = whole;
            d.length = fastDelay;
            d.lines.assign ((size_t) std::max (1, numChannels), std::vector<float> ((size_t) std::max (1, fastDelay), 0.0f));
            d.pos = 0;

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

        for (auto& d : alignDelays)
            d.clear();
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
        {
            active->reset();
            alignDelays[(size_t) idx].clear();
        }
    }

    juce::dsp::AudioBlock<float> upsample (const juce::dsp::AudioBlock<float>& block)
    {
        if (active == nullptr)
            return block;

        auto up = active->processSamplesUp (block);
        alignDelays[(size_t) factorIndex].process (up);
        return up;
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
        return active == nullptr ? 0 : alignDelays[(size_t) factorIndex].latency;
    }

    int getMaxLatencySamples() const
    {
        int m = 0;
        for (auto& d : alignDelays)
            m = std::max (m, d.latency);
        return m;
    }

    double getUpsampledRate() const { return baseSampleRate * factor; }
    int getFactor() const { return factor; }
    int getFactorIndex() const { return factorIndex; }

private:
    /** Whole-sample delay at the fast rate that tops the filter latency up to
     *  a whole number of host samples. Preallocated; real-time safe. */
    struct AlignDelay
    {
        std::vector<std::vector<float>> lines;
        int length = 0;
        int pos = 0;
        int latency = 0;

        void clear()
        {
            for (auto& l : lines)
                std::fill (l.begin(), l.end(), 0.0f);
            pos = 0;
        }

        void process (juce::dsp::AudioBlock<float>& block)
        {
            if (length <= 0)
                return;

            const int numCh = std::min ((int) block.getNumChannels(), (int) lines.size());
            const int n = (int) block.getNumSamples();
            int p = pos;

            for (int ch = 0; ch < numCh; ++ch)
            {
                auto* x = block.getChannelPointer ((size_t) ch);
                auto* line = lines[(size_t) ch].data();
                p = pos;

                for (int i = 0; i < n; ++i)
                {
                    const float out = line[p];
                    line[p] = x[i];
                    x[i] = out;
                    if (++p == length)
                        p = 0;
                }
            }

            pos = p;
        }
    };

    std::array<AlignDelay, kMaxFactorIndex + 1> alignDelays;
    std::array<std::unique_ptr<juce::dsp::Oversampling<float>>, kMaxFactorIndex + 1> stages;
    juce::dsp::Oversampling<float>* active = nullptr;
    int factor = 1;
    int factorIndex = 0;
    double baseSampleRate = 44100.0;
};

} // namespace pfs
