/*
 * ui-bench - measures the CPU cost of a plugin editor while it animates
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Loads a VST3, feeds it music-like audio in real time on its own thread
 * (so meters, graphs and analyzers move as they do in a DAW), opens the
 * editor in a window, and reports process CPU minus the audio thread's CPU
 * over a measuring window: that remainder is what the UI costs.
 */
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <sys/resource.h>
#include <ctime>

namespace
{
    double processCpuSeconds()
    {
        rusage u {};
        getrusage (RUSAGE_SELF, &u);
        return (double) u.ru_utime.tv_sec + u.ru_utime.tv_usec * 1e-6
             + (double) u.ru_stime.tv_sec + u.ru_stime.tv_usec * 1e-6;
    }

    double threadCpuSeconds()
    {
        timespec ts {};
        clock_gettime (CLOCK_THREAD_CPUTIME_ID, &ts);
        return (double) ts.tv_sec + (double) ts.tv_nsec * 1e-9;
    }

    /** Real-time paced audio: kick + bass + noisy hats, so every band moves. */
    class AudioFeeder : public juce::Thread
    {
    public:
        AudioFeeder (juce::AudioPluginInstance& p, double sr, int bs)
            : juce::Thread ("ui-bench audio"), plugin (p), sampleRate (sr), blockSize (bs) {}

        ~AudioFeeder() override { stopThread (2000); }

        std::atomic<double> audioCpu { 0.0 };

        void run() override
        {
            const int numCh = std::max (2, std::max (plugin.getTotalNumInputChannels(), plugin.getTotalNumOutputChannels()));
            juce::AudioBuffer<float> buf (numCh, blockSize);
            juce::MidiBuffer midi;
            juce::Random rng (1234);
            const double blockSeconds = blockSize / sampleRate;
            const auto start = juce::Time::getMillisecondCounterHiRes();
            long long n = 0;
            int blocks = 0;

            while (! threadShouldExit())
            {
                for (int i = 0; i < blockSize; ++i, ++n)
                {
                    const double t = (double) n / sampleRate;
                    const double beat = std::fmod (t, 0.5);           // 120 bpm
                    const double kick = 0.8 * std::exp (-beat * 18.0) * std::sin (2.0 * juce::MathConstants<double>::pi * (50.0 + 80.0 * std::exp (-beat * 30.0)) * beat);
                    const double bass = 0.25 * std::sin (2.0 * juce::MathConstants<double>::pi * 55.0 * t);
                    const double hat = 0.15 * std::exp (-std::fmod (t, 0.125) * 60.0) * (rng.nextFloat() * 2.0f - 1.0f);
                    const double pad = 0.1 * std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * t) * (0.5 + 0.5 * std::sin (t * 0.7));
                    const float s = (float) (kick + bass + hat + pad);
                    for (int ch = 0; ch < numCh; ++ch)
                        buf.setSample (ch, i, s);
                }

                plugin.processBlock (buf, midi);
                audioCpu.store (threadCpuSeconds(), std::memory_order_relaxed);

                ++blocks;
                const double due = start + blocks * blockSeconds * 1000.0;
                const double now = juce::Time::getMillisecondCounterHiRes();
                if (due > now)
                    juce::Thread::sleep ((int) (due - now));
            }
        }

    private:
        juce::AudioPluginInstance& plugin;
        double sampleRate;
        int blockSize;
    };
}

class UIBenchApp : public juce::JUCEApplication, private juce::Timer
{
public:
    const juce::String getApplicationName() override { return "ui-bench"; }
    const juce::String getApplicationVersion() override { return "0.1.0"; }
    bool moreThanOneInstanceAllowed() override { return true; }

    void initialise (const juce::String& commandLine) override
    {
        auto args = juce::StringArray::fromTokens (commandLine, true);
        args.removeEmptyStrings();
        for (auto& a : args)
            a = a.unquoted();

        if (args.isEmpty())
        {
            std::fprintf (stderr, "usage: ui-bench <plugin.vst3> [seconds=20] [width height] [--closed]\n");
            setApplicationReturnValue (2);
            quit();
            return;
        }

        editorClosed = args.contains ("--closed");
        args.removeString ("--closed");
        measureSeconds = args.size() > 1 ? args[1].getDoubleValue() : 20.0;
        if (args.size() > 3)
        {
            width = args[2].getIntValue();
            height = args[3].getIntValue();
        }

        formats.addFormat (std::make_unique<juce::VST3PluginFormat>());
        juce::OwnedArray<juce::PluginDescription> found;
        formats.getFormat (0)->findAllTypesForFile (found, args[0]);
        if (found.isEmpty())
        {
            std::fprintf (stderr, "could not load %s\n", args[0].toRawUTF8());
            setApplicationReturnValue (1);
            quit();
            return;
        }

        juce::String error;
        plugin = formats.createPluginInstance (*found[0], sampleRate, blockSize, error);
        if (plugin == nullptr)
        {
            std::fprintf (stderr, "could not create %s: %s\n", args[0].toRawUTF8(), error.toRawUTF8());
            setApplicationReturnValue (1);
            quit();
            return;
        }

        plugin->enableAllBuses();
        plugin->prepareToPlay (sampleRate, blockSize);
        name = found[0]->name;

        if (! editorClosed)
        {
            window = std::make_unique<juce::DocumentWindow> (name, juce::Colours::black, juce::DocumentWindow::closeButton);
            window->setUsingNativeTitleBar (true);
            auto* ed = plugin->createEditorAndMakeActive();
            if (width > 0 && height > 0)
                ed->setSize (width, height);
            window->setContentNonOwned (ed, true);
            window->centreWithSize (window->getWidth(), window->getHeight());
            window->setVisible (true);
            window->toFront (true);
        }

        feeder = std::make_unique<AudioFeeder> (*plugin, sampleRate, blockSize);
        feeder->startThread (juce::Thread::Priority::highest);

        phase = 0;
        startTimer (3000);   // warm-up
    }

    void shutdown() override
    {
        stopTimer();
        feeder.reset();
        if (window != nullptr)
            window->clearContentComponent();
        if (plugin != nullptr)
        {
            if (auto* ed = plugin->getActiveEditor())
                delete ed;
            plugin->releaseResources();
        }
        window.reset();
        plugin.reset();
    }

    void systemRequestedQuit() override { quit(); }
    void anotherInstanceStarted (const juce::String&) override {}

private:
    void timerCallback() override
    {
        if (phase == 0)
        {
            cpu0 = processCpuSeconds();
            audio0 = feeder->audioCpu.load();
            t0 = juce::Time::getMillisecondCounterHiRes();
            phase = 1;
            startTimer ((int) (measureSeconds * 1000.0));
            return;
        }

        stopTimer();
        const double wall = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
        const double total = processCpuSeconds() - cpu0;
        const double audio = feeder->audioCpu.load() - audio0;
        const double ui = total - audio;
        std::printf ("{\"plugin\":\"%s\",\"editor\":\"%s\",\"seconds\":%.1f,\"process_cpu_pct\":%.2f,\"audio_cpu_pct\":%.2f,\"ui_cpu_pct\":%.2f}\n",
                     name.toRawUTF8(), editorClosed ? "closed" : "open", wall,
                     100.0 * total / wall, 100.0 * audio / wall, 100.0 * ui / wall);
        std::fflush (stdout);
        quit();
    }

    juce::AudioPluginFormatManager formats;
    std::unique_ptr<juce::AudioPluginInstance> plugin;
    std::unique_ptr<juce::DocumentWindow> window;
    std::unique_ptr<AudioFeeder> feeder;
    juce::String name;
    double sampleRate = 48000.0;
    int blockSize = 128;
    double measureSeconds = 20.0;
    int width = 0, height = 0;
    bool editorClosed = false;
    int phase = 0;
    double cpu0 = 0.0, audio0 = 0.0, t0 = 0.0;
};

START_JUCE_APPLICATION (UIBenchApp)
