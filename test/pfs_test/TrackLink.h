/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <pfs_core/pfs_core.h>

namespace pfs::test
{

/**
 * Checks that a plugin is wired to the track link: other tracks see its output
 * under the name of its track, and name and priority are saved in the session.
 * The processor needs getTrackLink(). Create one static instance per plugin.
 */
template <typename Processor>
class TrackLinkTests : public juce::UnitTest
{
public:
    explicit TrackLinkTests (const juce::String& category) : juce::UnitTest ("Track link", category) {}

    void runTest() override
    {
        testOutputIsSeen();
        testState();
    }

private:
    void testOutputIsSeen()
    {
        beginTest ("Other tracks see the output under the track's name");
        Processor plugin;
        juce::AudioProcessor::TrackProperties properties;
        properties.name = "Lead Vocal";
        plugin.updateTrackProperties (properties);
        plugin.prepareToPlay (48000.0, 480);

        TrackLink watcher (link::PluginKind::eq);   // another track's window
        ClashMonitor monitor (watcher);

        juce::AudioBuffer<float> buffer (juce::jmax (plugin.getTotalNumInputChannels(), plugin.getTotalNumOutputChannels()), 480);
        juce::MidiBuffer midi;
        const ClashMonitor::Track* seen = nullptr;
        int loudest = 0;
        double phase = 0.0;
        for (int block = 0; block < 300; ++block)
        {
            buffer.clear();
            for (int i = 0; i < 480; ++i, phase += juce::MathConstants<double>::twoPi * 1000.0 / 48000.0)
                for (int ch = 0; ch < juce::jmin (2, plugin.getMainBusNumInputChannels()); ++ch)
                    buffer.setSample (ch, i, 0.1f * (float) std::sin (phase));
            plugin.processBlock (buffer, midi);
            monitor.update();

            seen = nullptr;
            for (auto& t : monitor.getTracks())
                if (t.name == "Lead Vocal")
                    seen = &t;
            if (seen != nullptr)
            {
                const auto& levels = seen->displayDb;
                loudest = (int) std::distance (levels.begin(), std::max_element (levels.begin(), levels.end()));
                if (levels[(size_t) loudest] > -23.0f)
                    break;
            }
            juce::Thread::sleep (10);
        }

        expect (seen != nullptr, "the track is not listed");
        if (seen == nullptr)
            return;
        expectWithinAbsoluteError (seen->displayDb[(size_t) loudest], -20.0f, 6.0f);
        expectWithinAbsoluteError (link::bandToHz ((float) loudest), 1000.0f, 80.0f);
        plugin.releaseResources();
    }

    void testState()
    {
        beginTest ("Name and priority are saved with the session");
        Processor a, b;
        a.getTrackLink().setCustomName ("Keys left");
        a.getTrackLink().setRole (link::Role::background);
        const auto saved = a.getTrackLink().toValueTree();

        juce::MemoryBlock state;
        a.getStateInformation (state);
        b.setStateInformation (state.getData(), (int) state.getSize());
        expect (b.getTrackLink().toValueTree().isEquivalentTo (saved));

        // Not kept twice
        juce::MemoryBlock again;
        b.getStateInformation (again);
        const auto xml = juce::AudioProcessor::getXmlFromBinary (again.getData(), (int) again.getSize());
        expect (xml != nullptr, "the state is not readable");
        if (xml != nullptr)
        {
            int count = 0;
            for (auto* child : xml->getChildIterator())
                count += child->hasTagName (TrackLink::stateType) ? 1 : 0;
            expectEquals (count, 1);
        }
    }
};

} // namespace pfs::test
