/*
 * pfs_test - shared conformance tests for the plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "AllocationGuard.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

namespace pfs::test
{
    using Buffer = juce::AudioBuffer<float>;

    inline double toDb (double gain) { return 20.0 * std::log10 (std::max (gain, 1.0e-12)); }

    inline bool allFinite (const Buffer& b)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                if (! std::isfinite (b.getSample (ch, i)))
                    return false;
        return true;
    }

    /** Three sines, not periodic over any short window, so misaligned or stale
        audio never nulls by accident. Peaks at `amp`; the first 5 ms fade in. */
    inline Buffer makeTones (int channels, int numSamples, double sampleRate, float amp)
    {
        Buffer b (channels, numSamples);
        const double w = juce::MathConstants<double>::twoPi / sampleRate;
        const double fade = 0.005 * sampleRate;
        for (int i = 0; i < numSamples; ++i)
        {
            const double v = (std::sin (w * 220.0 * i) + std::sin (w * 997.3 * i) + std::sin (w * 3511.7 * i)) / 3.0;
            const auto y = (float) (amp * v * std::min (1.0, i / fade));
            for (int ch = 0; ch < channels; ++ch)
                b.setSample (ch, i, ch % 2 == 0 ? y : 0.8f * y);
        }
        return b;
    }

    /** Band-limited click (windowed sinc, about 0.45 of the sample rate) at `pos`. */
    inline Buffer makeClick (int channels, int numSamples, int pos, float amp)
    {
        Buffer b (channels, numSamples);
        b.clear();
        for (int k = -16; k <= 16; ++k)
        {
            const double t = juce::MathConstants<double>::pi * k * 0.9;
            const double s = k == 0 ? 1.0 : std::sin (t) / t;
            const double w = 0.5 + 0.5 * std::cos (juce::MathConstants<double>::pi * k / 17.0);
            for (int ch = 0; ch < channels; ++ch)
                b.setSample (ch, pos + k, (float) (amp * s * w));
        }
        return b;
    }

    /** Largest |second difference|: a discontinuity shows up as a spike. */
    inline float maxSecondDifference (const Buffer& b, int channel, int from, int to, int* where = nullptr)
    {
        const float* x = b.getReadPointer (channel);
        float worst = 0.0f;
        for (int i = std::max (from, 2); i < std::min (to, b.getNumSamples()); ++i)
        {
            const float d = std::abs (x[i] - 2.0f * x[i - 1] + x[i - 2]);
            if (d > worst)
            {
                worst = d;
                if (where != nullptr)
                    *where = i;
            }
        }
        return worst;
    }

    inline juce::String paramId (const juce::AudioProcessorParameter& p)
    {
        if (auto* withId = dynamic_cast<const juce::AudioProcessorParameterWithID*> (&p))
            return withId->paramID;
        return p.getName (64);
    }

    inline juce::AudioProcessorParameter* findParam (juce::AudioProcessor& proc, const juce::String& id)
    {
        for (auto* p : proc.getParameters())
            if (paramId (*p) == id)
                return p;
        return nullptr;
    }

    /** Sets a parameter from its plain value (Hz, dB, choice index). */
    inline void setParam (juce::AudioProcessor& proc, const juce::String& id, float plainValue)
    {
        auto* p = dynamic_cast<juce::RangedAudioParameter*> (findParam (proc, id));
        if (p == nullptr)
        {
            // A typo here would quietly weaken every test that uses it.
            std::fprintf (stderr, "pfs_test: no parameter called '%s'\n", id.toRawUTF8());
            std::abort();
        }
        p->setValueNotifyingHost (p->convertTo0to1 (plainValue));
    }

    /** Plays audio through a processor the way a plugin wrapper does. */
    class Host
    {
    public:
        explicit Host (std::unique_ptr<juce::AudioProcessor> p) : proc (std::move (p)) {}

        ~Host() { proc->releaseResources(); }

        void prepare (double rate, int maxBlock)
        {
            sampleRate = rate;
            blockSize = maxBlock;
            proc->releaseResources();
            proc->setRateAndBufferSizeDetails (rate, maxBlock);
            proc->prepareToPlay (rate, maxBlock);
        }

        /** Main input/output set to `set`, every other bus off (or stereo). */
        bool setLayout (const juce::AudioChannelSet& set, bool otherBusesOn = false)
        {
            auto layout = proc->getBusesLayout();
            const auto other = otherBusesOn ? juce::AudioChannelSet::stereo() : juce::AudioChannelSet::disabled();
            for (auto* buses : { &layout.inputBuses, &layout.outputBuses })
                for (int i = 0; i < buses->size(); ++i)
                    buses->getReference (i) = i == 0 ? set : other;
            return proc->setBusesLayout (layout);
        }

        int numInputs() const  { return proc->getTotalNumInputChannels(); }
        int mainOutputs() const { return proc->getMainBusNumOutputChannels(); }

        /** Host bypass. Uses the plugin's own bypass parameter when it has one,
            processBlockBypassed otherwise, exactly like JUCE's wrappers. */
        void setBypassed (bool shouldBypass)
        {
            bypassed = shouldBypass;
            if (auto* p = proc->getBypassParameter())
                p->setValueNotifyingHost (shouldBypass ? 1.0f : 0.0f);
        }

        /** Processes one block in place. */
        void process (Buffer& b, juce::MidiBuffer& midi)
        {
            ScopedAllocationCounter counter;
            if (bypassed && proc->getBypassParameter() == nullptr)
                proc->processBlockBypassed (b, midi);
            else
                proc->processBlock (b, midi);
            allocations += counter.getCount();
        }

        using BlockCallback = std::function<void (int blockIndex)>;

        /** Runs `input` in blocks of `sizes` (repeated in a cycle; default: the
            prepared size) and returns the main output. Synths get a held chord. */
        Buffer run (const Buffer& input, const std::vector<int>& sizes = {}, const BlockCallback& beforeBlock = {})
        {
            const int total = input.getNumSamples();
            const int channels = std::max (numInputs(), proc->getTotalNumOutputChannels());
            Buffer out (std::max (1, mainOutputs()), total);
            juce::MidiBuffer midi;

            for (int pos = 0, index = 0, empty = 0; pos < total && empty < 1000; ++index)
            {
                const int wanted = sizes.empty() ? blockSize : sizes[(size_t) index % sizes.size()];
                const int n = std::min (wanted, total - pos);
                empty = n == 0 ? empty + 1 : 0;

                Buffer block (channels, n);
                block.clear();
                for (int ch = 0; ch < std::min (channels, input.getNumChannels()); ++ch)
                    block.copyFrom (ch, 0, input, ch, pos, n);

                midi.clear();
                if (pos == 0 && n > 0 && proc->acceptsMidi() && numInputs() == 0)
                    for (int note : { 48, 60, 67 })
                        midi.addEvent (juce::MidiMessage::noteOn (1, note, 0.8f), 0);

                if (beforeBlock)
                    beforeBlock (index);
                process (block, midi);
                for (int ch = 0; ch < std::min (out.getNumChannels(), channels); ++ch)
                    out.copyFrom (ch, pos, block, ch, 0, n);
                pos += n;
            }
            return out;
        }

        std::unique_ptr<juce::AudioProcessor> proc;
        double sampleRate = 48000.0;
        int blockSize = 512;
        bool bypassed = false;
        int allocations = 0;    // made inside process() so far
    };
}
