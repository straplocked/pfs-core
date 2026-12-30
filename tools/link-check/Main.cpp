/*
 * link-check - tests the track link and the clash detector
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "TestPlugin.h"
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

//==============================================================================
struct SettingsTests : juce::UnitTest
{
    SettingsTests() : juce::UnitTest ("Settings of other plugins", "link") {}

    static juce::MouseEvent mouse (juce::Component& c, juce::Point<float> at, juce::Point<float> down, int mods = 0, int clicks = 1, bool dragged = false)
    {
        return { juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier | mods),
                 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), down, juce::Time::getCurrentTime(), clicks, dragged };
    }
    static void drag (juce::Component& c, juce::Point<float> from, juce::Point<float> by, int mods = 0)
    {
        c.mouseDown (mouse (c, from, from, mods));
        for (int i = 1; i <= 5; ++i)
            c.mouseDrag (mouse (c, from + by * ((float) i / 5.0f), from, mods, 1, true));
        c.mouseUp (mouse (c, from + by, from, mods, 1, true));
    }

    static float valueOf (const SettingsSession& session, uint64_t id, const juce::String& parameter)
    {
        const auto table = session.getValues (id);
        for (uint32_t i = 0; i < table.count; ++i)
            if (table.parameters[i] == hashOf (parameter))
                return table.values[i];
        return -1000.0f;
    }

    void runTest() override
    {
        beginTest ("A plugin in another binary is read and changed");
        {
            juce::DynamicLibrary library;
            expect (library.open (LINK_PROBE_PATH), "probe not found");
            auto* start = (uint64_t (*) (const char*)) library.getFunction ("pluginStart");
            auto* update = (void (*)()) library.getFunction ("pluginUpdate");
            auto* get = (float (*) (const char*)) library.getFunction ("pluginGet");
            auto* stop = (void (*)()) library.getFunction ("pluginStop");
            expect (start != nullptr && update != nullptr && get != nullptr && stop != nullptr);

            const auto id = start ("Drums");
            SettingsSession session;
            const auto pump = [&] { session.update(); update(); session.update(); };
            pump();
            const auto* seen = session.find (id);
            expect (seen != nullptr);
            if (seen != nullptr)
            {
                expectEquals ((int) seen->state.numControls, 4);
                expectEquals (fromChars (seen->state.controls[0].name), juce::String ("Thresh"));
                expectEquals (fromChars (seen->state.controls[0].text), juce::String ("-20.0 dB"));
                expectEquals ((int) seen->state.controls[2].kind, (int) ControlState::choice);
                expectEquals ((int) seen->state.controls[2].steps, 3);
                expectEquals ((int) seen->state.controls[3].kind, (int) ControlState::toggle);
                expect (seen->state.hasCurve == 1 && seen->state.numHandles == 1);
            }
            expectEquals (valueOf (session, id, "threshold"), -20.0f);
            expectEquals (valueOf (session, id, "hidden"), 5.0f);

            expect (session.setValue (id, hashOf ("threshold"), -31.0f));
            expect (session.setValue (id, hashOf ("hidden"), 7.0f));
            expect (session.endGesture (id));
            pump();
            expectWithinAbsoluteError (get ("threshold"), -31.0f, 0.06f);
            expectWithinAbsoluteError (get ("hidden"), 7.0f, 0.06f);
            expectWithinAbsoluteError (valueOf (session, id, "threshold"), -31.0f, 0.06f);

            session.send (id, { SettingsCommand::undo, 0, 0.0f, 0.0f });
            pump();
            expectWithinAbsoluteError (get ("threshold"), -20.0f, 0.06f);
            expectWithinAbsoluteError (get ("hidden"), 5.0f, 0.06f);
            session.send (id, { SettingsCommand::redo, 0, 0.0f, 0.0f });
            pump();
            expectWithinAbsoluteError (get ("threshold"), -31.0f, 0.06f);

            // Nonsense from outside does nothing
            session.setValue (id, hashOf ("threshold"), std::numeric_limits<float>::quiet_NaN());
            session.setValue (id, 12345u, 3.0f);
            session.setValue (id, hashOf ("threshold"), 1.0e9f);
            session.send (id, { 999u, 0, 0.0f, 0.0f });
            pump();
            expectWithinAbsoluteError (get ("threshold"), 0.0f, 0.06f);

            const auto presets = session.getPresets (id);
            expectEquals ((int) presets.size(), 2);
            session.send (id, { SettingsCommand::loadPreset, hashOf ("Loud"), 1.0f, 0.0f });
            pump();
            expectWithinAbsoluteError (get ("threshold"), -40.0f, 0.06f);
            expectEquals (fromChars (session.find (id)->state.presetName), juce::String ("Loud"));
            session.send (id, { SettingsCommand::resetSettings, 0, 0.0f, 0.0f });
            pump();
            expectWithinAbsoluteError (get ("threshold"), -20.0f, 0.06f);

            // A full queue refuses instead of losing something
            int sent = 0;
            while (sent < 1000 && session.setValue (id, hashOf ("threshold"), -1.0f - (float) (sent % 50)))
                ++sent;
            expectEquals (sent, (int) SettingsSlot::kQueueSize);
            pump();
            expect (session.endGesture (id));
            pump();

            stop();
            session.update();
            expect (session.find (id) == nullptr, "a removed plugin is still listed");
            expect (! session.setValue (id, hashOf ("threshold"), 0.0f));
        }

        beginTest ("Nobody publishes while no window is open");
        {
            TestPlugin a ("Bass");
            SettingsSession session;
            session.update();
            a.publisher->update();
            session.update();
            juce::Thread::sleep (1100);
            a.set ("threshold", -33.0f);
            a.publisher->update();
            expectEquals (valueOf (session, a.link.getId(), "threshold"), -20.0f);
            session.update();
            a.publisher->update();
            expectWithinAbsoluteError (valueOf (session, a.link.getId(), "threshold"), -33.0f, 0.06f);
        }

        beginTest ("The window lists tracks in the order of the session");
        {
            Rig rig;
            rig.plugins[0]->link.setHostIndex (7);
            rig.plugins[1]->link.setHostIndex (2);
            rig.plugins[2]->link.setHostIndex (2);
            rig.run (40);
            const auto cards = rig.panel.getCards();
            expectEquals ((int) cards.size(), 3);
            if (cards.size() == 3)
            {
                expectEquals (cards[0].track, juce::String ("Guitar"));
                expectEquals (cards[1].track, juce::String ("Guitar"));
                expectEquals (cards[2].track, juce::String ("Drums"));
                // Audio passes through [2] first
                expect (cards[0].id == rig.id (2) && cards[1].id == rig.id (1), "not in the order of the chain");
            }
            rig.panel.setFilter ("dru");
            expectEquals ((int) rig.panel.getCards().size(), 1);
            rig.panel.setFilter ("");
            rig.panel.setKind ((int) PluginKind::eq);
            expectEquals ((int) rig.panel.getCards().size(), 0);
            rig.panel.setKind (0);
            expectEquals ((int) rig.panel.getCards().size(), 3);
        }

        beginTest ("Dragging a control moves it on every selected plugin");
        {
            Rig rig;
            rig.run (5);
            rig.plugins[1]->set ("threshold", -30.0f);
            rig.run (2);
            auto* first = rig.card (0);
            const auto at = rig.panel.getControlBounds (rig.id (0), 0).getCentre();
            drag (*first, at, { 36.0f, 0.0f });     // a fifth of the range: 12 dB
            rig.run (2);
            expectWithinAbsoluteError (rig.plugins[0]->get ("threshold"), -8.0f, 0.1f);
            expectWithinAbsoluteError (rig.plugins[1]->get ("threshold"), -30.0f, 0.1f);

            const juce::Point<float> titleBar (30.0f, 10.0f);
            for (int i : { 0, 1 })
            {
                auto* c = rig.card (i);
                c->mouseDown (mouse (*c, titleBar, titleBar, juce::ModifierKeys::shiftModifier));
                c->mouseUp (mouse (*c, titleBar, titleBar, juce::ModifierKeys::shiftModifier));
            }
            juce::Thread::sleep (160);
            rig.run (2);
            drag (*rig.card (0), at, { -36.0f, 0.0f });
            rig.run (2);
            expectWithinAbsoluteError (rig.plugins[0]->get ("threshold"), -20.0f, 0.1f);
            expectWithinAbsoluteError (rig.plugins[1]->get ("threshold"), -42.0f, 0.1f);
            expectWithinAbsoluteError (rig.plugins[2]->get ("threshold"), -20.0f, 0.1f);

            // One undo step each
            juce::Thread::sleep (160);
            rig.plugins[1]->undo.undo();
            expectWithinAbsoluteError (rig.plugins[1]->get ("threshold"), -30.0f, 0.1f);

            // Double-click: back to the default
            auto* c = rig.card (1);
            c->mouseDoubleClick (mouse (*c, at, at, 0, 2));
            rig.run (2);
            expectWithinAbsoluteError (rig.plugins[1]->get ("threshold"), -20.0f, 0.1f);

            // A click on a list goes on, a click on a switch switches
            const auto mode = rig.panel.getControlBounds (rig.id (2), 2).getCentre();
            c = rig.card (2);
            c->mouseDown (mouse (*c, mode, mode));
            c->mouseUp (mouse (*c, mode, mode));
            rig.run (2);
            expectEquals (rig.plugins[2]->get ("mode"), 1.0f);

            const juce::Point<float> bypass ((float) c->getWidth() - 15.0f, 10.0f);
            c->mouseDown (mouse (*c, bypass, bypass));
            c->mouseUp (mouse (*c, bypass, bypass));
            rig.run (2);
            expectEquals (rig.plugins[2]->get ("bypass"), 1.0f);
        }

        beginTest ("Dots on the curve move, reset and are added");
        {
            Rig rig;
            rig.run (5);
            auto* c = rig.card (0);
            const auto dot = rig.panel.getHandlePosition (rig.id (0), 0);
            drag (*c, dot, { 30.0f, -10.0f });
            rig.run (2);
            expectGreaterThan (rig.plugins[0]->get ("freq"), 1500.0f);
            expectGreaterThan (rig.plugins[0]->get ("gain"), 1.0f);
            juce::Thread::sleep (160);
            rig.run (2);
            const auto moved = rig.panel.getHandlePosition (rig.id (0), 0);
            expectWithinAbsoluteError (moved.x, dot.x + 30.0f, 1.0f);
            expectWithinAbsoluteError (moved.y, dot.y - 10.0f, 1.0f);
            c->mouseDoubleClick (mouse (*c, moved, moved, 0, 2));
            rig.run (2);
            expectWithinAbsoluteError (rig.plugins[0]->get ("gain"), 0.0f, 0.01f);
            const juce::Point<float> empty (20.0f, 40.0f);
            c->mouseDoubleClick (mouse (*c, empty, empty, 0, 2));
            rig.run (2);
            expectEquals (rig.plugins[0]->added, 1);
        }

        beginTest ("Every size draws, and a removed plugin leaves the list");
        {
            Rig rig;
            rig.run (20);
            for (int size = 0; size < AllPluginsPanel::kNumSizes; ++size)
            {
                rig.panel.setSize (size);
                rig.run (1);
                const auto image = rig.panel.createComponentSnapshot (rig.panel.getLocalBounds());
                expect (image.isValid());
                if (const auto folder = juce::SystemStats::getEnvironmentVariable ("PFS_SHOTS", {}); folder.isNotEmpty())
                {
                    juce::FileOutputStream out (juce::File (folder).getChildFile ("panel-" + juce::String (size) + ".png"));
                    juce::PNGImageFormat().writeImageToStream (image, out);
                }
            }
            auto* c = rig.card (0);
            const juce::Point<float> titleBar (30.0f, 10.0f);
            c->mouseDoubleClick (mouse (*c, titleBar, titleBar, 0, 2));
            expectEquals ((int) rig.panel.getCards().size(), 1);
            rig.plugins.erase (rig.plugins.begin());        // while it is shown large
            rig.run (3);
            expectEquals ((int) rig.panel.getCards().size(), 2);
        }

        beginTest ("Cost of the window with 60 plugins");
        {
            std::vector<std::unique_ptr<TestPlugin>> many;
            for (int i = 0; i < 60; ++i)
                many.push_back (std::make_unique<TestPlugin> ("Track " + juce::String (i / 3)));
            AllPluginsPanel panel (many[0]->link, {});
            panel.juce::Component::setSize (1200, 800);
            panel.setVisible (false);
            panel.setVisible (true);
            double publishUs = 0.0, refreshUs = 0.0;
            for (int i = 0; i < 40; ++i)
            {
                auto t = nowUs();
                for (auto& p : many)
                    p->publisher->update();
                publishUs += (double) (nowUs() - t);
                t = nowUs();
                panel.refresh();
                refreshUs += (double) (nowUs() - t);
                juce::Thread::sleep (5);
            }
            logMessage ("  publishing " + juce::String (publishUs / 40.0 / 60.0, 1) + " us per plugin, window refresh "
                        + juce::String (refreshUs / 40000.0, 2) + " ms");
            expectEquals ((int) panel.getCards().size(), 60);
        }
    }

    /** Three plugins on two tracks, and a window. */
    struct Rig
    {
        Rig() : panel (watcher, {})
        {
            for (auto* track : { "Drums", "Guitar", "Guitar" })
                plugins.push_back (std::make_unique<TestPlugin> (track));
            panel.juce::Component::setSize (900, 600);
            panel.setVisible (false);
            panel.setVisible (true);
            // The link's own thread announces them, 20 times a second
            for (int i = 0; i < 100 && panel.getCards().size() < plugins.size(); ++i)
                run (1);
        }
        uint64_t id (int i) const { return plugins[(size_t) i]->link.getId(); }
        juce::Component* card (int i) const
        {
            for (const auto& c : panel.getCards())
                if (c.id == id (i))
                    return c.component;
            return nullptr;
        }
        void run (int times)
        {
            juce::AudioBuffer<float> b (2, 480);
            for (int t = 0; t < times; ++t)
            {
                for (size_t i = plugins.size(); i-- > 0;)
                {
                    source.render (b);
                    plugins[i]->link.pushOutput (b);
                    juce::Thread::sleep (1);
                    plugins[i]->publisher->update();
                }
                panel.refresh();
                juce::Thread::sleep (times > 10 ? 30 : 5);
            }
        }
        TrackLink watcher { PluginKind::eq };
        Source source { 400.0f, 0.7f, 0.5f, 3 };
        std::vector<std::unique_ptr<TestPlugin>> plugins;
        AllPluginsPanel panel;
    };
};

static DetectorTests detectorTests;
static LinkTests linkTests;
static SettingsTests settingsTests;

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    PresetLibrary::setFolderForTests (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("link-check-presets"));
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
