/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <algorithm>
#include <vector>

namespace pfs
{

/**
 * @brief Host bypass that keeps time and does not click.
 *
 * JUCE's default processBlockBypassed() passes the input straight through, so
 * a plugin with latency jumps forward in time when it is bypassed. This class
 * delays the bypassed signal by the plugin's latency and crossfades (10 ms).
 *
 * While bypassed the plugin's own processing does not run, so bypass still
 * saves CPU. When it comes back, its delay lines hold audio from before the
 * bypass; the delayed input keeps playing until those have been flushed.
 *
 * Call process() from both processBlock (bypassed = false) and
 * processBlockBypassed (bypassed = true) with the same `render` callable, which
 * runs the plugin on the buffer in place. Blocks of any size are fine. No
 * allocation outside prepare().
 */
class HostBypass
{
public:
    void prepare (double sampleRate, int maxBlockSize, int numChannels, int maxLatencySamples)
    {
        maxLatency = std::max (0, maxLatencySamples);
        fadeStep = (float) (1.0 / std::max (1.0, 0.01 * sampleRate));
        ring.setSize (std::max (1, numChannels), maxLatency + 1, false, true, false);
        dry.setSize (std::max (1, numChannels), std::max (1, maxBlockSize), false, true, false);
        reset();
    }

    void reset()
    {
        ring.clear();
        writePos = 0;
        flushSamples = 0;
        first = true;
    }

    /** `latency`: the latency currently reported to the host. */
    template <typename Render>
    void process (juce::AudioBuffer<float>& buffer, int latency, bool bypassed, Render&& render)
    {
        latency = std::clamp (latency, 0, maxLatency);
        if (first)      // playback starts in this state, nothing to fade from
        {
            wet = bypassed ? 0.0f : 1.0f;
            first = false;
        }

        if (! bypassed && wet >= 1.0f)
        {
            remember (buffer);
            render (buffer);
            return;
        }
        if (bypassed && wet <= 0.0f)
        {
            delay (buffer, latency);
            flushSamples = 2 * latency;     // twice: linear-phase kernels ring on both sides
            return;
        }

        // Switching: run both paths and crossfade.
        const int n = buffer.getNumSamples();
        const int channels = std::min (buffer.getNumChannels(), ring.getNumChannels());
        if (n > dry.getNumSamples())
        {
            // Larger than the host announced: no room for a dry copy, so finish
            // the switch at once instead of allocating.
            wet = bypassed ? 0.0f : 1.0f;
            flushSamples = 0;
            process (buffer, latency, bypassed, render);
            return;
        }

        for (int ch = 0; ch < channels; ++ch)
            dry.copyFrom (ch, 0, buffer, ch, 0, n);
        juce::AudioBuffer<float> delayed (dry.getArrayOfWritePointers(), channels, n);
        delay (delayed, latency);
        render (buffer);

        for (int i = 0; i < n; ++i)
        {
            if (bypassed)
                wet = std::max (0.0f, wet - fadeStep);
            else if (flushSamples > 0)
                --flushSamples;
            else
                wet = std::min (1.0f, wet + fadeStep);

            for (int ch = 0; ch < channels; ++ch)
            {
                const float d = delayed.getSample (ch, i);
                // Exactly dry at 0: the plugin's output may still hold anything
                buffer.setSample (ch, i, wet <= 0.0f ? d : d + wet * (buffer.getSample (ch, i) - d));
            }
        }
    }

private:
    /** Stores the input without changing it. */
    void remember (const juce::AudioBuffer<float>& buffer)
    {
        const int size = ring.getNumSamples();
        const int n = buffer.getNumSamples();
        const int start = std::max (0, n - size);       // only the newest samples matter
        int pos = (writePos + start) % size;
        for (int done = start; done < n;)
        {
            const int len = std::min (n - done, size - pos);
            for (int ch = 0; ch < std::min (buffer.getNumChannels(), ring.getNumChannels()); ++ch)
                ring.copyFrom (ch, pos, buffer, ch, done, len);
            done += len;
            pos = (pos + len) % size;
        }
        writePos = pos;
    }

    /** Delays `buffer` in place and stores the input. */
    void delay (juce::AudioBuffer<float>& buffer, int latency)
    {
        const int size = ring.getNumSamples();
        const int n = buffer.getNumSamples();
        for (int ch = 0; ch < std::min (buffer.getNumChannels(), ring.getNumChannels()); ++ch)
        {
            float* line = ring.getWritePointer (ch);
            float* x = buffer.getWritePointer (ch);
            int w = writePos;
            int r = (writePos + size - latency) % size;
            for (int i = 0; i < n; ++i)
            {
                line[w] = x[i];
                x[i] = line[r];
                if (++w == size) w = 0;
                if (++r == size) r = 0;
            }
        }
        writePos = (writePos + n) % size;
    }

    juce::AudioBuffer<float> ring, dry;
    int maxLatency = 0, writePos = 0, flushSamples = 0;
    float wet = 1.0f, fadeStep = 0.002f;
    bool first = true;
};

} // namespace pfs
