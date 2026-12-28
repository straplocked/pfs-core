/*
 * pfs_test - shared conformance tests for the plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "Host.h"

namespace pfs::test
{
    /** A named group of settings, applied to a fresh processor. */
    struct Setup
    {
        juce::String name;
        std::function<void (juce::AudioProcessor&)> apply;

        /** How far the output may differ between buffer sizes. Raise it only for
            something that updates on a grid that restarts with every block. */
        float blockSizeToleranceDb = -80.0f;

        /** Samples between the reported and the measured delay. Only for
            minimum-phase filters, whose delay depends on the frequency. */
        int latencyTolerance = 0;
    };

    /** Describes one plugin to the conformance tests. */
    struct Config
    {
        juce::String category;      // UnitTest category, e.g. "AdvancedEQ"
        std::function<std::unique_ptr<juce::AudioProcessor>()> create;

        /** Settings where the plugin should pass audio through unchanged apart
            from its latency (at -12 dBFS). One for each thing that adds latency.
            Used by the latency and bypass checks. */
        std::vector<Setup> neutral;

        /** Settings where the plugin works hard. */
        std::vector<Setup> busy;

        /** Main bus layouts that must work. */
        std::vector<juce::AudioChannelSet> layouts { juce::AudioChannelSet::mono(), juce::AudioChannelSet::stereo() };

        /** Applied before each parameter sweep, so the swept control is audible. */
        std::function<void (juce::AudioProcessor&)> sweepBase;

        /** Which parameters to sweep (default: all). For plugins with many
            identical bands, one band is enough. */
        std::function<bool (const juce::String& id)> sweepParam;

        /** Controls that are allowed to jump, such as a style switch or
            "listen to the sidechain". Everything else must be click-free. */
        juce::StringArray mayClick;

        /** Controls that click today and should not. They are logged on every
            run instead of failing it, and the test fails once one is fixed, so
            the list stays honest. */
        juce::StringArray knownClicks;

        /** Largest allowed jump, relative to the peak level (0.03 = -30 dB). */
        float clickLimit = 0.03f;

        /** Seconds after the input stops until the output has to be silent.
            Longer for echoes and reverbs. */
        double silentAfter = 3.5;

        /** Largest output peak during sweeps. */
        float maxPeak = 64.0f;

        /** Optional: factory presets. */
        std::function<int (juce::AudioProcessor&)> numPresets;
        std::function<void (juce::AudioProcessor&, int index)> loadPreset;
    };

    /** Adds every factory preset of a plugin whose processor has the usual
        getPresetManager() (user presets on the machine are left alone). */
    template <typename Processor>
    void addFactoryPresets (Config& c)
    {
        c.numPresets = [] (juce::AudioProcessor& p)
        {
            int n = 0;
            for (const auto& preset : static_cast<Processor&> (p).getPresetManager().getAllPresets())
                n += preset.isFactory ? 1 : 0;
            return n;
        };
        c.loadPreset = [] (juce::AudioProcessor& p, int index)
        {
            static_cast<Processor&> (p).getPresetManager().applyPreset (index);     // factory presets come first
        };
    }

    class ConformanceTests : public juce::UnitTest
    {
    public:
        explicit ConformanceTests (Config c)
            : juce::UnitTest ("Conformance (pfs_test)", c.category), config (std::move (c)) {}

        void runTest() override
        {
            testLayouts();
            testBlockSizes();
            testBadInput();
            testSilence();
            testState();
            testAllocations();
            testSweeps();
            testPresets();

            if (isEffect())
            {
                testLatency();
                testBypassAlignment();
                testBypassClicks();
            }
            reportSpeed();
        }

    private:
        static constexpr double kRate = 48000.0;
        static constexpr float kNeutralLevel = 0.25f;

        Config config;

        //======================================================================
        bool isEffect() const { return config.create()->getTotalNumInputChannels() > 0; }

        std::unique_ptr<Host> makeHost (const Setup* setup = nullptr) const
        {
            auto host = std::make_unique<Host> (config.create());
            // Offline mode: plugins that build kernels on a background thread
            // must then be deterministic.
            host->proc->setNonRealtime (true);
            if (setup != nullptr && setup->apply)
                setup->apply (*host->proc);
            return host;
        }

        std::vector<Setup> allSetups() const
        {
            std::vector<Setup> all { { "defaults", {} } };
            all.insert (all.end(), config.neutral.begin(), config.neutral.end());
            all.insert (all.end(), config.busy.begin(), config.busy.end());
            return all;
        }

        std::vector<Setup> busySetups() const
        {
            return config.busy.empty() ? std::vector<Setup> { { "defaults", {} } } : config.busy;
        }

        static Buffer tones (const Host& h, double seconds, float amp)
        {
            return makeTones (std::max (1, h.numInputs()), (int) (seconds * h.sampleRate), h.sampleRate, amp);
        }

        /** Peak of (output - input delayed by `latency`) in dB re. the input peak. */
        static double nullDepthDb (const Buffer& in, const Buffer& out, int latency, int from, int to)
        {
            float worst = 0.0f, peak = 0.0f;
            for (int ch = 0; ch < std::min (in.getNumChannels(), out.getNumChannels()); ++ch)
                for (int i = std::max (from, 0); i < std::min (to, out.getNumSamples()); ++i)
                {
                    const float x = i >= latency ? in.getSample (ch, i - latency) : 0.0f;
                    const float error = std::abs (out.getSample (ch, i) - x);
                    if (! std::isfinite (error))
                        return 200.0;
                    worst = std::max (worst, error);
                    peak = std::max (peak, std::abs (x));
                }
            return toDb (worst / std::max (peak, 1.0e-9f));
        }

        //======================================================================
        void testLayouts()
        {
            beginTest ("Layouts and sample rates: every combination plays, other buses on or off");
            for (const auto& set : config.layouts)
                for (bool otherBuses : { false, true })
                    for (double rate : { 44100.0, 96000.0, 192000.0 })
                        for (const auto& setup : busySetups())
                        {
                            const auto where = set.getDescription() + (otherBuses ? " + sidechain" : "")
                                               + ", " + juce::String (rate) + " Hz, " + setup.name;
                            auto h = makeHost (&setup);
                            expect (h->setLayout (set, otherBuses), "layout refused: " + where);
                            h->prepare (rate, 256);
                            expectEquals (h->mainOutputs(), set.size(), where);
                            const auto out = h->run (tones (*h, 0.1, 0.7f));
                            expect (allFinite (out), "NaN or infinity in the output: " + where);
                            expect (out.getMagnitude (0, out.getNumSamples()) > 0.0f, "silent output: " + where);
                        }
        }

        void testBlockSizes()
        {
            beginTest ("Block sizes: 0, 1, odd and larger than announced give the same audio");
            for (const auto& setup : allSetups())
            {
                auto render = [&] (const std::vector<int>& sizes)
                {
                    auto h = makeHost (&setup);
                    h->prepare (kRate, 512);
                    return h->run (tones (*h, 0.4, 0.7f), sizes);
                };
                const auto expected = render ({ 512 });
                const auto odd = render ({ 512, 1, 0, 333, 7, 64, 2 });
                const auto large = render ({ 512, 2048, 1500 });
                expect (allFinite (odd) && allFinite (large), setup.name + ": NaN or infinity");
                const double oddDb = nullDepthDb (expected, odd, 0, 0, expected.getNumSamples());
                const double largeDb = nullDepthDb (expected, large, 0, 0, expected.getNumSamples());
                expect (oddDb < setup.blockSizeToleranceDb, setup.name + ": odd blocks differ by " + juce::String (oddDb, 1) + " dB");
                expect (largeDb < setup.blockSizeToleranceDb, setup.name + ": oversized blocks differ by " + juce::String (largeDb, 1) + " dB");
            }
        }

        void testBadInput()
        {
            if (! isEffect())
                return;

            beginTest ("Bad input: recovers after NaN, infinity and absurd levels");
            for (const auto& setup : allSetups())
            {
                struct Bad { const char* name; float value; };
                for (auto bad : { Bad { "NaN", std::numeric_limits<float>::quiet_NaN() },
                                  Bad { "infinity", std::numeric_limits<float>::infinity() },
                                  Bad { "1e20", 1.0e20f } })
                {
                    auto h = makeHost (&setup);
                    h->setLayout (juce::AudioChannelSet::stereo(), true);
                    h->prepare (kRate, 256);
                    // Long enough that the second half is past the plugin's delay
                    auto in = tones (*h, 0.1 + 4.0 * h->proc->getLatencySamples() / kRate, kNeutralLevel);
                    h->run (tones (*h, 2.0, kNeutralLevel));    // as before the second measurement: echoes may still sound
                    const auto clean = h->run (in);
                    auto poisoned = in;
                    for (int ch = 0; ch < in.getNumChannels(); ++ch)
                        poisoned.setSample (ch, 1000 + 10 * ch, bad.value);
                    h->run (poisoned);
                    h->run (tones (*h, 2.0, kNeutralLevel));    // time for meters and envelopes to let go
                    const auto after = h->run (in);
                    const auto where = setup.name + " after " + bad.name;
                    expect (allFinite (after), where + ": output stays broken");
                    if (allFinite (after))
                    {
                        const auto n = after.getNumSamples();
                        const double change = toDb (after.getRMSLevel (0, n / 2, n / 2)) - toDb (clean.getRMSLevel (0, n / 2, n / 2));
                        expect (std::abs (change) < 3.0, where + ": level off by " + juce::String (change, 1) + " dB");
                    }
                }
            }
        }

        void testSilence()
        {
            if (! isEffect())
                return;

            beginTest ("Silence: the output dies away, without denormals");
            for (const auto& setup : allSetups())
            {
                auto h = makeHost (&setup);
                h->prepare (kRate, 256);
                h->run (tones (*h, 0.2, 0.7f));
                Buffer quiet (h->numInputs(), (int) ((config.silentAfter + 0.5) * kRate));
                quiet.clear();
                const auto out = h->run (quiet);
                bool denormal = false;
                for (int ch = 0; ch < out.getNumChannels(); ++ch)
                    for (int i = 0; i < out.getNumSamples(); ++i)
                        denormal = denormal || std::fpclassify (out.getSample (ch, i)) == FP_SUBNORMAL;
                expect (! denormal, setup.name + ": denormal output");
                const int tail = (int) (0.5 * kRate);
                const double level = toDb (out.getMagnitude (out.getNumSamples() - tail, tail));
                expect (level < -90.0, setup.name + ": still " + juce::String (level, 1) + " dBFS after " + juce::String (config.silentAfter, 1) + " s");
            }
        }

        //======================================================================
        static void randomise (juce::AudioProcessor& p, juce::Random& rng)
        {
            for (auto* param : p.getParameters())
            {
                float v = rng.nextFloat();
                if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param))
                    v = ranged->convertTo0to1 (ranged->convertFrom0to1 (v));    // a value the control can hold
                param->setValueNotifyingHost (v);
            }
        }

        void expectSameParams (juce::AudioProcessor& a, juce::AudioProcessor& b, const juce::String& what)
        {
            for (int i = 0; i < a.getParameters().size(); ++i)
                expectWithinAbsoluteError (b.getParameters()[i]->getValue(), a.getParameters()[i]->getValue(), 1.0e-5f,
                                           what + ": " + paramId (*a.getParameters()[i]));
        }

        /** Equal, apart from rounding in the last digits of a number: turning a
            value into 0..1 and back is not exact, and differs per platform. */
        static bool sameState (const juce::MemoryBlock& a, const juce::MemoryBlock& b)
        {
            if (a == b)
                return true;
            const auto xmlA = juce::AudioProcessor::getXmlFromBinary (a.getData(), (int) a.getSize());
            const auto xmlB = juce::AudioProcessor::getXmlFromBinary (b.getData(), (int) b.getSize());
            return xmlA != nullptr && xmlB != nullptr && sameXml (*xmlA, *xmlB);
        }

        static bool sameXml (const juce::XmlElement& a, const juce::XmlElement& b)
        {
            if (a.getTagName() != b.getTagName() || a.getNumAttributes() != b.getNumAttributes()
                || a.getNumChildElements() != b.getNumChildElements())
                return false;

            const auto isNumber = [] (const juce::String& s) { return s.isNotEmpty() && s.containsOnly ("0123456789.-+eE"); };
            for (int i = 0; i < a.getNumAttributes(); ++i)
            {
                const auto& name = a.getAttributeName (i);
                const auto& va = a.getAttributeValue (i);
                const auto vb = b.getStringAttribute (name);
                if (! b.hasAttribute (name))
                    return false;
                if (va == vb)
                    continue;
                if (! isNumber (va) || ! isNumber (vb))
                    return false;
                const double x = va.getDoubleValue(), y = vb.getDoubleValue();
                if (std::abs (x - y) > 1.0e-5 * juce::jmax (1.0e-3, std::abs (x), std::abs (y)))
                    return false;
            }
            for (int i = 0; i < a.getNumChildElements(); ++i)
                if (! sameXml (*a.getChildElement (i), *b.getChildElement (i)))
                    return false;
            return true;
        }

        void testState()
        {
            beginTest ("State: every parameter survives save and load; bad data is ignored");
            juce::Random rng (2026);
            auto reused = config.create();
            for (int round = 0; round < 5; ++round)
            {
                auto a = config.create();
                randomise (*a, rng);
                juce::MemoryBlock saved, again;
                a->getStateInformation (saved);

                auto fresh = config.create();
                fresh->setStateInformation (saved.getData(), (int) saved.getSize());
                expectSameParams (*a, *fresh, "new instance");
                fresh->getStateInformation (again);
                expect (sameState (saved, again), "saving, loading and saving again gives different data");

                randomise (*reused, rng);
                reused->setStateInformation (saved.getData(), (int) saved.getSize());
                expectSameParams (*a, *reused, "instance already in use");

                const char junk[] = "this is not a plugin state";
                reused->setStateInformation (junk, (int) sizeof (junk));
                reused->setStateInformation (nullptr, 0);
                reused->setStateInformation (saved.getData(), (int) saved.getSize() / 2);
                expectSameParams (*a, *reused, "after bad data");
            }

            beginTest ("State: loading a session while audio plays stays clean");
            for (const auto& setup : busySetups())
            {
                auto source = makeHost (&setup);
                juce::MemoryBlock saved;
                source->proc->getStateInformation (saved);
                auto h = makeHost();
                h->prepare (kRate, 128);
                const auto out = h->run (tones (*h, 0.4, 0.5f), {}, [&] (int block)
                {
                    if (block == 50)
                        h->proc->setStateInformation (saved.getData(), (int) saved.getSize());
                });
                expect (allFinite (out), setup.name + ": NaN or infinity");
                expect (out.getMagnitude (0, out.getNumSamples()) < config.maxPeak, setup.name + ": runaway level");
            }
        }

        //======================================================================
        void testAllocations()
        {
            beginTest ("Real-time safety: processing never allocates or frees memory");
            if (! ScopedAllocationCounter::isSupported())
            {
                logMessage ("   skipped: no allocation hook on this platform");
                return;
            }
            for (const auto& setup : allSetups())
            {
                auto h = makeHost (&setup);
                h->proc->setNonRealtime (false);
                h->prepare (kRate, 256);
                h->run (tones (*h, 0.1, 0.7f), { 256, 100, 1 });
                expectEquals (h->allocations, 0, setup.name);
            }

            beginTest ("Real-time safety: changing any parameter never allocates while playing");
            auto h = makeHost();
            if (config.sweepBase)
                config.sweepBase (*h->proc);
            h->proc->setNonRealtime (false);
            h->prepare (kRate, 128);
            const auto in = tones (*h, 0.02, 0.5f);
            for (auto* param : sweptParams (*h->proc))
            {
                const float original = param->getValue();
                for (float v : { 0.0f, 0.5f, 1.0f, original })
                {
                    h->allocations = 0;
                    param->setValueNotifyingHost (v);
                    h->run (in);
                    expectEquals (h->allocations, 0, paramId (*param) + " -> " + juce::String (v, 2));
                }
            }
        }

        //======================================================================
        std::vector<juce::AudioProcessorParameter*> sweptParams (juce::AudioProcessor& p) const
        {
            std::vector<juce::AudioProcessorParameter*> result;
            for (auto* param : p.getParameters())
                if (! config.sweepParam || config.sweepParam (paramId (*param)))
                    result.push_back (param);
            return result;
        }

        void testSweeps()
        {
            beginTest ("Automation: sweeping and jumping every parameter is finite, bounded and click-free");
            juce::StringArray report;
            int count = 0;
            {
                auto p = config.create();
                count = (int) sweptParams (*p).size();
            }
            for (int index = 0; index < count; ++index)
            {
                auto h = makeHost();
                if (config.sweepBase)
                    config.sweepBase (*h->proc);
                auto* param = sweptParams (*h->proc)[(size_t) index];
                const auto id = paramId (*param);
                h->prepare (kRate, 128);

                // Hold, ramp 0 to 1, hold, jump to 0, hold. A 220 Hz sine is
                // smooth enough for small jumps to stand out.
                const int hold = 60, ramp = 120, blocks = hold * 3 + ramp;
                Buffer in (std::max (1, h->numInputs()), blocks * 128);
                for (int i = 0; i < in.getNumSamples(); ++i)
                    for (int ch = 0; ch < in.getNumChannels(); ++ch)
                        in.setSample (ch, i, (float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * 220.0 * i / kRate)
                                                      * (ch % 2 == 0 ? 1.0 : 0.8)));
                const auto out = h->run (in, {}, [&] (int block)
                {
                    if (block >= hold && block < hold + ramp)
                        param->setValueNotifyingHost ((float) (block - hold) / (float) (ramp - 1));
                    else if (block == 2 * hold + ramp)
                        param->setValueNotifyingHost (0.0f);
                });

                expect (allFinite (out), id + ": NaN or infinity");
                const float peak = out.getMagnitude (0, out.getNumSamples());
                expect (peak < config.maxPeak, id + ": runaway level " + juce::String (peak));

                if (isEffect())
                {
                    float jump = 0.0f;
                    int jumpAt = 0;
                    for (int ch = 0; ch < out.getNumChannels(); ++ch)
                    {
                        int at = 0;
                        const float j = maxSecondDifference (out, ch, hold * 128 / 2, out.getNumSamples(), &at);
                        if (j > jump)
                        {
                            jump = j;
                            jumpAt = at;
                        }
                    }
                    jump /= std::max (peak, 1.0e-6f);
                    if (jump > 0.5f * config.clickLimit)
                        report.add (id + " " + juce::String (jump, 3));
                    if (config.knownClicks.contains (id))
                    {
                        logMessage ("   KNOWN ISSUE: " + id + " clicks, " + juce::String (toDb (jump), 1) + " dB re. peak");
                        expect (jump >= config.clickLimit, id + " no longer clicks: take it off knownClicks");
                    }
                    else if (! config.mayClick.contains (id))
                        expect (jump < config.clickLimit, id + ": click, " + juce::String (toDb (jump), 1) + " dB re. peak, at sample "
                                                          + juce::String (jumpAt) + (jumpAt < (2 * hold + ramp) * 128 ? " (sweeping up)" : " (jump to minimum)"));
                }
            }
            if (! report.isEmpty())
                logMessage ("   largest jumps / peak: " + report.joinIntoString (", "));
        }

        void testPresets()
        {
            if (! config.numPresets || ! config.loadPreset)
                return;

            beginTest ("Presets: every factory preset plays cleanly and survives save and load");
            const int count = config.numPresets (*config.create());
            expect (count > 0, "no presets found");
            for (int i = 0; i < count; ++i)
            {
                const auto preset = "preset " + juce::String (i);
                auto h = makeHost();
                config.loadPreset (*h->proc, i);
                h->prepare (kRate, 256);
                const auto out = h->run (tones (*h, 0.2, 0.5f));
                expect (allFinite (out), preset + ": NaN or infinity");
                expect (out.getMagnitude (0, out.getNumSamples()) < config.maxPeak, preset + ": runaway level");

                juce::MemoryBlock saved;
                h->proc->getStateInformation (saved);
                auto copy = config.create();
                copy->setStateInformation (saved.getData(), (int) saved.getSize());
                expectSameParams (*h->proc, *copy, preset);
            }
        }

        //======================================================================
        void testLatency()
        {
            beginTest ("Latency: reported before playback and equal to the measured delay");
            for (const auto& setup : config.neutral)
                for (double rate : { 44100.0, 48000.0, 96000.0 })
                {
                    auto h = makeHost (&setup);
                    h->prepare (rate, 480);
                    const int atPrepare = h->proc->getLatencySamples();
                    const int pos = 4000;
                    const auto out = h->run (makeClick (h->numInputs(), pos + 4000 + atPrepare, pos, kNeutralLevel));
                    const int reported = h->proc->getLatencySamples();
                    int measured = 0;
                    for (int i = 0; i < out.getNumSamples(); ++i)
                        if (std::abs (out.getSample (0, i)) > std::abs (out.getSample (0, measured)))
                            measured = i;
                    const auto where = setup.name + " at " + juce::String (rate) + " Hz";
                    expect (std::abs (measured - pos - reported) <= setup.latencyTolerance,
                            where + ": measured delay " + juce::String (measured - pos) + ", reported " + juce::String (reported));
                    expectEquals (atPrepare, reported, where + ": latency changed after playback started");
                }
        }

        void testBypassAlignment()
        {
            beginTest ("Bypass: output is the input delayed by the reported latency");
            for (const auto& setup : config.neutral)
            {
                auto h = makeHost (&setup);
                h->setBypassed (true);
                h->prepare (kRate, 256);
                const auto in = tones (*h, 1.0, kNeutralLevel);
                const auto out = h->run (in, { 256, 1, 100, 1024 });
                const double db = nullDepthDb (in, out, h->proc->getLatencySamples(), 0, out.getNumSamples());
                expect (db < -100.0, setup.name + ": bypassed output is off by " + juce::String (db, 1) + " dB");
            }

            beginTest ("Bypass: switching it while playing neither shifts nor repeats audio");
            for (const auto& setup : config.neutral)
            {
                auto nullDepth = [&] (bool switching)
                {
                    auto h = makeHost (&setup);
                    h->prepare (kRate, 256);
                    const auto in = tones (*h, 2.0, kNeutralLevel);
                    const auto out = h->run (in, {}, [&] (int block)
                    {
                        if (switching && block % 90 == 60)       // on at 60, off at 90, on at 150...
                            h->setBypassed (true);
                        else if (switching && block % 90 == 0)
                            h->setBypassed (false);
                    });
                    const int latency = h->proc->getLatencySamples();
                    return nullDepthDb (in, out, latency, latency + 2400, out.getNumSamples());
                };

                // Oversampling filters are not perfectly flat, so allow what
                // the plugin already differs from its input without switching.
                const double steady = nullDepth (false);
                const double db = nullDepth (true);
                expect (db < std::max (-50.0, steady + 1.0),
                        setup.name + ": audio breaks when bypass is switched (" + juce::String (db, 1) + " dB, " + juce::String (steady, 1) + " dB without)");
            }
        }

        /** Logged only: a time limit would fail on a busy machine. */
        void reportSpeed()
        {
            beginTest ("Speed: share of one core at 48 kHz, 256-sample buffers (logged, never fails)");
            for (const auto& setup : busySetups())
            {
                auto h = makeHost (&setup);
                h->prepare (kRate, 256);
                const auto in = tones (*h, 0.5, 0.5f);
                h->run (in);    // warm up

                double best = 1.0e9;
                for (int i = 0; i < 3; ++i)
                {
                    const auto start = juce::Time::getMillisecondCounterHiRes();
                    h->run (in);
                    best = std::min (best, juce::Time::getMillisecondCounterHiRes() - start);
                }
                logMessage ("   " + setup.name + ": " + juce::String (best / 500.0 * 100.0, 2) + "%");
            }
            expect (true);
        }

        void testBypassClicks()
        {
            beginTest ("Bypass: switching it while the plugin is working does not click");
            for (const auto& setup : busySetups())
            {
                auto h = makeHost (&setup);
                h->prepare (kRate, 128);
                Buffer in (h->numInputs(), 128 * 600);
                for (int i = 0; i < in.getNumSamples(); ++i)
                    for (int ch = 0; ch < in.getNumChannels(); ++ch)
                        in.setSample (ch, i, (float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * 220.0 * i / kRate)));
                const auto out = h->run (in, {}, [&] (int block)
                {
                    if (block == 201 || block == 401)
                        h->setBypassed (block == 201);
                });
                const float peak = out.getMagnitude (0, out.getNumSamples());
                const float steady = maxSecondDifference (out, 0, 128 * 100, 128 * 200) / peak;
                const float worst = maxSecondDifference (out, 0, 128 * 200, out.getNumSamples()) / peak;
                expect (worst < std::max (config.clickLimit, 1.5f * steady),
                        setup.name + ": click, " + juce::String (toDb (worst), 1) + " dB re. peak");
            }
        }
    };
}
