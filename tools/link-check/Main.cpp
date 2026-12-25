/*
 * link-check - tests the track link and the clash detector
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <pfs_core/pfs_core.h>
#include <iostream>
#include <thread>

using namespace pfs;
using namespace pfs::link;
using Bands = ClashDetector::Bands;

namespace
{
    /** A bump in dB around a frequency, falling off on both sides. */
    Bands bump (float hz, float peakDb, float dbPerOctave)
    {
        Bands b;
        for (int i = 0; i < kNumBands; ++i)
            b[(size_t) i] = juce::jmax (kFloorDb, peakDb - dbPerOctave * std::abs (std::log2 (bandToHz ((float) i) / hz)));
        return b;
    }

    Bands louderOf (Bands a, const Bands& b)
    {
        for (size_t i = 0; i < a.size(); ++i)
            a[i] = juce::jmax (a[i], b[i]);
        return a;
    }

    Bands clash (const Bands& a, const Bands& b)
    {
        return ClashDetector::compare (ClashDetector::makeProfile (a), ClashDetector::makeProfile (b));
    }

    float peakOf (const Bands& b) { return *std::max_element (b.begin(), b.end()); }
    float peakHz (const Bands& b) { return bandToHz ((float) (std::max_element (b.begin(), b.end()) - b.begin())); }

    /** Middle of the clash in Hz, weighted by strength. */
    float centreHz (const Bands& b)
    {
        float sum = 0.0f, centre = 0.0f;
        for (int i = 0; i < kNumBands; ++i)
        {
            sum += b[(size_t) i];
            centre += (float) i * b[(size_t) i];
        }
        return bandToHz (centre / juce::jmax (1.0e-6f, sum));
    }

    /** Band-limited noise, in blocks, like a track would play it. */
    struct Source
    {
        Source (float hz, float q, float gain, int seed) : level (gain), random (seed)
        {
            for (auto& f : filters)
                f.setCoefficients (juce::IIRCoefficients::makeBandPass (48000.0, hz, q));
        }
        void render (juce::AudioBuffer<float>& b)
        {
            for (int i = 0; i < b.getNumSamples(); ++i)
            {
                float v = level * (random.nextFloat() * 2.0f - 1.0f);
                for (auto& f : filters)     // 12 dB per octave on both sides
                    v = f.processSingleSampleRaw (v);
                b.setSample (0, i, v);
                b.setSample (1, i, v);
            }
        }
        float level;
        juce::Random random;
        std::array<juce::IIRFilter, 2> filters;
    };

    juce::AudioProcessor::TrackProperties named (const juce::String& name, uint32_t colour = 0)
    {
        juce::AudioProcessor::TrackProperties p;
        p.name = name;
        if (colour != 0)
            p.colourARGB = colour;
        return p;
    }
}

//==============================================================================
struct DetectorTests : juce::UnitTest
{
    DetectorTests() : juce::UnitTest ("Clash detector", "link") {}

    void runTest() override
    {
        beginTest ("Two tracks strong in the same range clash there");
        {
            const auto c = clash (bump (2500.0f, -25.0f, 12.0f), bump (2500.0f, -25.0f, 12.0f));
            logMessage ("  peak " + juce::String (peakOf (c), 2) + " at " + juce::String (centreHz (c), 0) + " Hz");
            expect (peakOf (c) > 0.4f);
            expectWithinAbsoluteError (std::log2 (centreHz (c) / 2500.0f), 0.0f, 0.5f);
        }

        beginTest ("Tracks in different ranges do not clash");
        expectLessThan (peakOf (clash (bump (80.0f, -20.0f, 24.0f), bump (3000.0f, -25.0f, 24.0f))), 0.1f);

        beginTest ("Rumble under a guitar is no clash with the bass");
        {
            const auto bass = bump (70.0f, -18.0f, 18.0f);
            const auto guitar = louderOf (bump (1200.0f, -24.0f, 14.0f), bump (60.0f, -62.0f, 6.0f));
            const auto c = clash (bass, guitar);
            for (int i = 0; i < (int) hzToBand (120.0f); ++i)
                expectLessThan (c[(size_t) i], 0.1f);
        }

        beginTest ("A track over silence does not clash");
        {
            Bands silent;
            silent.fill (kFloorDb);
            expectEquals (peakOf (clash (bump (1000.0f, -20.0f, 12.0f), silent)), 0.0f);
            expectEquals (peakOf (clash (silent, silent)), 0.0f);
        }

        beginTest ("A lead buried under another track counts, a buried background does not");
        {
            const auto quiet = ClashDetector::makeProfile (bump (2500.0f, -40.0f, 12.0f));
            const auto loud = ClashDetector::makeProfile (bump (2500.0f, -22.0f, 12.0f));
            expect (peakOf (ClashDetector::compare (quiet, loud, ClashDetector::Priority::firstLeads)) > 0.8f);
            expectLessThan (peakOf (ClashDetector::compare (quiet, loud, ClashDetector::Priority::secondLeads)), 0.05f);
        }

        beginTest ("String noise far above a bass does not clash with a vocal");
        {
            const auto bass = louderOf (bump (70.0f, -18.0f, 9.0f), bump (2500.0f, -58.0f, 6.0f));
            const auto vocal = louderOf (bump (300.0f, -25.0f, 9.0f), bump (3000.0f, -42.0f, 9.0f));
            const auto c = clash (bass, vocal);
            float worst = 0.0f;
            for (int i = (int) hzToBand (1500.0f); i < kNumBands; ++i)
                worst = juce::jmax (worst, c[(size_t) i]);
            logMessage ("  " + juce::String (worst, 2));
            expectLessThan (worst, 0.15f);
        }

        beginTest ("Order does not matter, and results stay in range");
        {
            juce::Random r (7);
            for (int n = 0; n < 200; ++n)
            {
                const auto a = bump (bandToHz (r.nextFloat() * 95.0f), -60.0f * r.nextFloat(), 3.0f + 30.0f * r.nextFloat());
                const auto b = bump (bandToHz (r.nextFloat() * 95.0f), -60.0f * r.nextFloat(), 3.0f + 30.0f * r.nextFloat());
                const auto ab = clash (a, b), ba = clash (b, a);
                for (size_t i = 0; i < ab.size(); ++i)
                {
                    expect (std::isfinite (ab[i]) && ab[i] >= 0.0f && ab[i] <= 1.0f);
                    expectWithinAbsoluteError (ab[i], ba[i], 1.0e-5f);
                }
            }
        }

        beginTest ("The answer barely depends on the listening level");
        {
            const auto quiet = peakOf (clash (bump (700.0f, -45.0f, 12.0f), bump (900.0f, -45.0f, 12.0f)));
            const auto loud = peakOf (clash (bump (700.0f, -15.0f, 12.0f), bump (900.0f, -15.0f, 12.0f)));
            expectWithinAbsoluteError (quiet, loud, 0.1f);
        }

        beginTest ("Moving one track down in the shared range eases the clash");
        {
            const auto lead = bump (2500.0f, -25.0f, 10.0f);
            auto other = louderOf (bump (2500.0f, -25.0f, 10.0f), bump (300.0f, -22.0f, 10.0f));
            const auto sum = [] (const Bands& b)    // within the range that is turned down
            {
                return std::accumulate (b.begin() + (int) hzToBand (1700.0f), b.begin() + (int) hzToBand (3700.0f), 0.0f);
            };
            const float first = sum (clash (lead, other));
            float last = first;
            for (int step = 0; step < 3; ++step)
            {
                for (int i = 0; i < kNumBands; ++i)
                    if (std::abs (std::log2 (bandToHz ((float) i) / 2500.0f)) < 0.7f)
                        other[(size_t) i] -= 3.0f;
                const float now = sum (clash (lead, other));
                logMessage ("  " + juce::String (-3 * (step + 1)) + " dB: " + juce::String (now, 1) + " of " + juce::String (first, 1));
                expectLessThan (now, last);
                last = now;
            }
            expectLessThan (last, 0.5f * first);
        }
    }
};

//==============================================================================
struct LinkTests : juce::UnitTest
{
    LinkTests() : juce::UnitTest ("Track link", "link") {}

    /** Plays the given steps for a while in 10 ms blocks while a window is open. */
    template <typename Fn>
    void play (ClashMonitor& monitor, double seconds, Fn&& block)
    {
        const auto start = nowMs();
        int n = 0;
        while (nowMs() - start < (int64_t) (seconds * 1000.0))
        {
            block();
            if (++n % 5 == 0)
                monitor.update();
            std::this_thread::sleep_for (std::chrono::milliseconds (10));
        }
    }

    static const ClashMonitor::Track* byName (const ClashMonitor& m, const juce::String& name)
    {
        for (auto& t : m.getTracks())
            if (t.name == name)
                return &t;
        return nullptr;
    }

    void runTest() override
    {
        juce::AudioBuffer<float> buffer (2, 480);

        beginTest ("Shared memory is available");
        {
            juce::SharedResourcePointer<LinkMemory> memory;
            expect (memory->isShared());
        }

        beginTest ("The published level is right at every sample rate");
        for (double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
        {
            TrackLink a (PluginKind::eq);
            a.prepare (rate);
            ClashMonitor monitor (a);
            double phase = 0.0;
            juce::AudioBuffer<float> big (2, (int) (rate * 0.01));
            play (monitor, 1.0, [&]
            {
                for (int i = 0; i < big.getNumSamples(); ++i, phase += 1000.0 / rate)
                {
                    // Left only: must read 3 dB lower than the same sine on both sides
                    big.setSample (0, i, (float) std::sin (juce::MathConstants<double>::twoPi * phase));
                    big.setSample (1, i, 0.0f);
                }
                a.pushOutput (big);
            });
            expect (monitor.getOwnTrack() != nullptr);
            const auto& levels = monitor.getOwnTrack()->levelsDb;
            float sum = 0.0f;
            for (auto l : levels)
                sum += std::pow (10.0f, l / 10.0f);
            expectWithinAbsoluteError (10.0f * std::log10 (sum), -6.02f, 0.5f);
            expectWithinAbsoluteError (peakHz (levels), 1000.0f, 40.0f);
            // Between two FFT bins the peak reads up to 1.4 dB low
            expectWithinAbsoluteError (peakOf (monitor.getOwnTrack()->displayDb), -3.7f, 0.8f);
        }

        beginTest ("Instances in different binaries see each other, clash and suggest a cut");
        {
            juce::DynamicLibrary library;
            expect (library.open (LINK_PROBE_PATH));
            auto start = (void (*) (const char*)) library.getFunction ("probeStart");
            auto push = (void (*) (float*, float*, int)) library.getFunction ("probePush");
            auto stop = (void (*)()) library.getFunction ("probeStop");
            expect (start != nullptr && push != nullptr && stop != nullptr);

            TrackLink vocal (PluginKind::eq), bass (PluginKind::eq), bus (PluginKind::limiter);
            for (auto* l : { &vocal, &bass, &bus })
                l->prepare (48000.0);
            vocal.setTrackProperties (named ("Vocal"));
            bass.setTrackProperties (named ("Bass"));
            bus.setTrackProperties (named ("Main"));
            start ("Guitar \xc3\xa9");

            Source v (2500.0f, 1.0f, 0.5f, 1), g (2500.0f, 1.0f, 0.5f, 2), b (70.0f, 2.0f, 0.8f, 3);
            ClashMonitor monitor (vocal);
            play (monitor, 6.0, [&]
            {
                v.render (buffer); vocal.pushOutput (buffer); bus.pushOutput (buffer);
                b.render (buffer); bass.pushOutput (buffer);
                g.render (buffer); push (buffer.getWritePointer (0), buffer.getWritePointer (1), 480);
            });

            expectEquals ((int) monitor.getTracks().size(), 4);
            const auto* guitar = byName (monitor, juce::String::fromUTF8 ("Guitar \xc3\xa9"));
            expect (guitar != nullptr && byName (monitor, "Main") != nullptr && byName (monitor, "Main")->ignored);
            expect (monitor.getTracks().front().isSelf);

            logMessage ("  highlight " + juce::String (peakOf (monitor.getOwnClash()), 2) + " at "
                        + juce::String (peakHz (monitor.getOwnClash()), 0) + " Hz");
            expect (peakOf (monitor.getOwnClash()) > 0.3f);

            expect (! monitor.getClashes().empty());
            if (guitar != nullptr && ! monitor.getClashes().empty())
            {
                const auto& worst = monitor.getClashes().front();
                logMessage ("  worst " + juce::String (worst.score, 2) + " at " + juce::String (worst.hz, 0)
                            + " Hz, cut " + juce::String (worst.cut.gainDb, 1) + " dB, Q " + juce::String (worst.cut.q, 2));
                expectWithinAbsoluteError (std::log2 (worst.hz / 2500.0f), 0.0f, 0.7f);
                expect (worst.giveWay == guitar->id, "the vocal keeps its place");
                expect (worst.cut.gainDb <= -2.0f && worst.cut.gainDb >= -6.0f);
                for (auto& c : monitor.getClashes())
                    expect (monitor.findTrack (c.trackA)->name != "Bass" && monitor.findTrack (c.trackB)->name != "Bass");
                expect (! monitor.sendCut (guitar->id, worst.cut), "a compressor takes no cuts");
            }

            const auto bassId = byName (monitor, "Bass")->id;
            monitor.setReference (bassId);
            play (monitor, 0.3, [&] { v.render (buffer); vocal.pushOutput (buffer); });
            expectLessThan (peakOf (monitor.getOwnClash()), 0.1f, "nothing red against the bass alone");

            stop();
            monitor.update();
            expectEquals ((int) monitor.getTracks().size(), 3, "a removed plugin disappears at once");
        }

        beginTest ("Plugins on one track count as one, and the last in the chain speaks");
        {
            TrackLink eq (PluginKind::eq), comp (PluginKind::compressor), other (PluginKind::eq);
            for (auto* l : { &eq, &comp, &other })
                l->prepare (48000.0);
            // Live sends name and colour separately
            for (auto* l : { &eq, &comp })
            {
                l->setTrackProperties (named ("Keys"));
                juce::AudioProcessor::TrackProperties colour;
                colour.colourARGB = 0x112233;
                l->setTrackProperties (colour);
            }
            other.setTrackProperties (named ("Keys", 0x445566));   // same name, other colour

            Source s (1000.0f, 1.0f, 0.5f, 4);
            ClashMonitor monitor (eq);
            play (monitor, 2.5, [&]
            {
                s.render (buffer);
                eq.pushOutput (buffer);
                buffer.applyGain (0.1f);    // the compressor turns it down 20 dB
                comp.pushOutput (buffer);
            });
            expectEquals ((int) monitor.getTracks().size(), 2);
            const auto* own = monitor.getOwnTrack();
            expect (own != nullptr && own->numInstances == 2);
            if (own != nullptr)
                logMessage ("  level shown " + juce::String (peakOf (own->levelsDb), 1) + " dB");
            expect (own != nullptr && peakOf (own->levelsDb) < -40.0f, "shows the level after the compressor");
            expect (monitor.getClashes().empty(), "a track does not clash with itself");

            const auto id = own != nullptr ? own->id : 0u;
            comp.setCustomName ("Rhodes");
            eq.setRole (Role::background);
            std::this_thread::sleep_for (std::chrono::milliseconds (500));
            monitor.update();
            own = monitor.getOwnTrack();
            expect (own != nullptr && own->name == "Rhodes" && own->id == id && own->role == Role::background);
        }

        beginTest ("Cuts and priorities reach the other track");
        {
            TrackLink a (PluginKind::eq), b (PluginKind::eq);
            a.setTrackProperties (named ("A"));
            b.setTrackProperties (named ("B"));
            std::vector<CutRequest> received;
            b.setCutHandler ([&] (const CutRequest& c) { received.push_back (c); });
            ClashMonitor monitor (a);
            // Waits as long as it takes on a busy computer, up to 3 seconds
            const auto waitFor = [&] (auto&& done)
            {
                for (int i = 0; i < 150 && ! done(); ++i)
                    juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
            };
            waitFor ([&] { monitor.update(); return byName (monitor, "B") != nullptr; });
            expect (byName (monitor, "B") != nullptr);
            if (auto* t = byName (monitor, "B"))
                expect (monitor.sendCut (t->id, { 2500.0f, -3.5f, 1.4f }));
            waitFor ([&] { return ! received.empty(); });
            int changes = 0;
            b.setChangeHandler ([&] { ++changes; });
            if (auto* t = byName (monitor, "B"))
                monitor.sendRole (t->id, Role::lead);
            waitFor ([&] { return changes > 0; });
            expect (b.getRole() == Role::lead && a.getRole() == Role::automatic && changes == 1);
            expectEquals ((int) received.size(), 1);
            if (! received.empty())
            {
                expectEquals (received[0].hz, 2500.0f);
                expectEquals (received[0].gainDb, -3.5f);
            }
        }

        beginTest ("Nothing is analysed while no window is open");
        {
            TrackLink a (PluginKind::eq);
            a.prepare (48000.0);
            std::this_thread::sleep_for (std::chrono::milliseconds (2200));
            buffer.clear();
            buffer.setSample (0, 0, 1.0f);
            for (int i = 0; i < 20; ++i)
            {
                a.pushOutput (buffer);
                std::this_thread::sleep_for (std::chrono::milliseconds (10));
            }
            juce::SharedResourcePointer<LinkMemory> memory;
            for (auto& slot : memory->get().slots)
                if (slot.owner.load() == a.getId())
                {
                    SlotSpectrum s;
                    expect (slot.spectrum.read (s));
                    expectEquals (peakOf (s.db), kFloorDb);
                }
        }

        beginTest ("The state round-trips");
        {
            TrackLink a (PluginKind::eq), b (PluginKind::eq);
            a.setRole (Role::lead);
            a.setCustomName ("Lead Vox");
            b.fromValueTree (a.toValueTree());
            expect (b.getRole() == Role::lead && b.getTrackName() == "Lead Vox");
        }

        beginTest ("Cost of an open window with 40 tracks");
        {
            std::vector<std::unique_ptr<TrackLink>> links;
            juce::Random r (5);
            std::vector<Source> sources;
            for (int i = 0; i < 40; ++i)
            {
                links.push_back (std::make_unique<TrackLink> (PluginKind::eq));
                links.back()->prepare (48000.0);
                links.back()->setTrackProperties (named ("T" + juce::String (i)));
                sources.emplace_back (60.0f * std::pow (100.0f, r.nextFloat()), 0.7f, 0.5f, i);
            }
            ClashMonitor monitor (*links.front());
            double updateMs = 0.0, pushMs = 0.0;
            int updates = 0, pushes = 0;
            const auto start = nowMs();
            while (nowMs() - start < 3000)
            {
                for (size_t i = 0; i < links.size(); ++i)
                {
                    sources[i].render (buffer);
                    const auto t = nowUs();
                    links[i]->pushOutput (buffer);
                    pushMs += (double) (nowUs() - t) / 1000.0;
                    ++pushes;
                }
                const auto t = nowUs();
                monitor.update();
                updateMs += (double) (nowUs() - t) / 1000.0;
                ++updates;
                std::this_thread::sleep_for (std::chrono::milliseconds (30));
            }
            logMessage ("  window update " + juce::String (updateMs / updates, 3) + " ms, audio thread "
                        + juce::String (1000.0 * pushMs / pushes, 2) + " us per 480 samples, clashes "
                        + juce::String (monitor.getClashes().size()));
            expect (monitor.getTracks().size() == 40);
        }

        beginTest ("Adding and removing instances while others run");
        {
            TrackLink fixed (PluginKind::eq);
            fixed.prepare (48000.0);
            ClashMonitor monitor (fixed);
            std::atomic<bool> stop { false };
            std::thread audio ([&]
            {
                juce::AudioBuffer<float> b (2, 128);
                b.clear();
                while (! stop.load())
                    fixed.pushOutput (b);
            });
            juce::Random r (9);
            std::vector<std::unique_ptr<TrackLink>> links;
            for (int i = 0; i < 300; ++i)
            {
                if (r.nextBool() || links.empty())
                    links.push_back (std::make_unique<TrackLink> (PluginKind::multiband));
                else
                    links.erase (links.begin() + r.nextInt ((int) links.size()));
                monitor.update();
                std::this_thread::sleep_for (std::chrono::milliseconds (2));
            }
            links.clear();
            stop.store (true);
            audio.join();
            monitor.update();
            expectEquals ((int) monitor.getTracks().size(), 1);
        }
    }
};

static DetectorTests detectorTests;
static LinkTests linkTests;

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    struct Runner : juce::UnitTestRunner
    {
        void logMessage (const juce::String& m) override { std::cout << m << std::endl; }
    } runner;
    runner.setAssertOnFailure (false);
    runner.runTestsInCategory ("link");
    int failures = 0;
    for (int i = 0; i < runner.getNumResults(); ++i)
        failures += runner.getResult (i)->failures;
    std::cout << (failures == 0 ? "All passed" : juce::String (failures) + " failed") << std::endl;
    return failures == 0 ? 0 : 1;
}
