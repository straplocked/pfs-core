/*
 * test-kit-check - proves that pfs_test catches what it claims to catch
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define PFS_TEST_IMPLEMENTATION 1
#include <pfs_test/pfs_test.h>

namespace
{
    using Buffer = juce::AudioBuffer<float>;

    enum class Bug
    {
        none, wrongLatency, lateLatency, unalignedBypass, staleAudioAfterBypass, clickingBypass,
        forgottenParameter, crashesOnJunkState, keepsNaN, blockSizeDependent, allocates,
        allocatesOnChange, clickingGain, monoRefused, neverSilent, denormals, runaway, badPreset
    };

    /** A gain with a fixed delay (so it has latency) and one optional bug. */
    class TinyEffect : public juce::AudioProcessor
    {
    public:
        static constexpr int kDelay = 700;

        explicit TinyEffect (Bug b)
            : juce::AudioProcessor (BusesProperties()
                  .withInput ("In", juce::AudioChannelSet::stereo(), true)
                  .withOutput ("Out", juce::AudioChannelSet::stereo(), true)
                  .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)),
              bug (b),
              state (*this, nullptr, "Tiny", layout())
        {
        }

        static juce::AudioProcessorValueTreeState::ParameterLayout layout()
        {
            juce::AudioProcessorValueTreeState::ParameterLayout l;
            l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { "gain", 1 }, "Gain",
                       juce::NormalisableRange<float> (0.0f, 2.0f), 1.0f),
                   std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "mode", 1 }, "Mode",
                       juce::StringArray { "A", "B", "C" }, 0));
            return l;
        }

        bool isBusesLayoutSupported (const BusesLayout& l) const override
        {
            const auto main = l.getMainOutputChannelSet();
            if (bug == Bug::monoRefused && main == juce::AudioChannelSet::mono())
                return false;
            return main == l.getMainInputChannelSet()
                   && (main == juce::AudioChannelSet::mono() || main == juce::AudioChannelSet::stereo());
        }

        void prepareToPlay (double rate, int) override
        {
            ring.setSize (2, 1 << 16);
            ring.clear();
            pos = 0;
            mean = 0.0f;
            wet.reset (rate, 0.01);
            wet.setCurrentAndTargetValue (1.0f);
            smoothGain.reset (rate, 0.02);
            smoothGain.setCurrentAndTargetValue (state.getRawParameterValue ("gain")->load());
            lastMode = state.getRawParameterValue ("mode")->load();
            setLatencySamples (bug == Bug::lateLatency ? 0 : reportedLatency());
        }

        int reportedLatency() const { return bug == Bug::wrongLatency ? kDelay + 1 : kDelay; }

        using juce::AudioProcessor::processBlock;
        using juce::AudioProcessor::processBlockBypassed;

        void processBlock (Buffer& b, juce::MidiBuffer&) override
        {
            if (bug == Bug::allocates)
                scratch = std::make_unique<Buffer> (2, b.getNumSamples() + 1);
            const float mode = state.getRawParameterValue ("mode")->load();
            if (bug == Bug::allocatesOnChange && ! juce::exactlyEqual (mode, lastMode))
                scratch = std::make_unique<Buffer> (2, 64);
            lastMode = mode;
            setLatencySamples (reportedLatency());
            render (b, false);
        }

        void processBlockBypassed (Buffer& b, juce::MidiBuffer&) override
        {
            if (bug != Bug::unalignedBypass)
                render (b, true);
        }

        void render (Buffer& b, bool bypassed)
        {
            juce::ScopedNoDenormals noDenormals;
            wet.setTargetValue (bypassed ? 0.0f : 1.0f);
            if (bug == Bug::clickingBypass)
                wet.setCurrentAndTargetValue (bypassed ? 0.0f : 1.0f);
            const float target = state.getRawParameterValue ("gain")->load();
            smoothGain.setTargetValue (target);
            if (bug == Bug::clickingGain)
                smoothGain.setCurrentAndTargetValue (target);
            const float blockGain = bug == Bug::blockSizeDependent ? 1.0f + 0.0001f * (float) b.getNumSamples() : 1.0f;

            const int channels = std::min (getMainBusNumInputChannels(), 2);
            const int size = ring.getNumSamples();
            for (int i = 0; i < b.getNumSamples(); ++i)
            {
                const float g = smoothGain.getNextValue();
                const float w = wet.getNextValue();
                for (int ch = 0; ch < channels; ++ch)
                {
                    float x = b.getSample (ch, i);
                    if (bug == Bug::keepsNaN)
                        mean = 0.999f * mean + 0.001f * x;
                    else if (! std::isfinite (x) || std::abs (x) > 1.0e6f)
                        x = 0.0f;
                    const bool frozen = bug == Bug::staleAudioAfterBypass && bypassed;
                    if (! frozen)
                        ring.setSample (ch, pos, x);
                    const float delayed = ring.getSample (ch, (pos + size - kDelay) % size);
                    float y = delayed * (w * g * blockGain + 1.0f - w) + 1.0e-12f * mean;
                    if (bug == Bug::neverSilent)
                        y += 0.001f;
                    if (bug == Bug::runaway && g > 1.9f)
                        y *= 1000.0f;
                    if (bug == Bug::denormals && juce::exactlyEqual (delayed, 0.0f))
                        y = std::numeric_limits<float>::denorm_min();
                    b.setSample (ch, i, y);
                }
                if (! (bug == Bug::staleAudioAfterBypass && bypassed))
                    pos = (pos + 1) % size;
            }
        }

        void getStateInformation (juce::MemoryBlock& d) override
        {
            auto tree = state.copyState();
            if (bug == Bug::forgottenParameter)
                for (int i = tree.getNumChildren(); --i >= 0;)
                    if (tree.getChild (i)["id"] == juce::var ("mode"))
                        tree.removeChild (i, nullptr);
            copyXmlToBinary (*tree.createXml(), d);
        }

        void setStateInformation (const void* data, int size) override
        {
            auto xml = getXmlFromBinary (data, size);
            if (xml != nullptr)
                state.replaceState (juce::ValueTree::fromXml (*xml));
            else if (bug == Bug::crashesOnJunkState)    // a crash would end the run; losing the settings is the mild form
                state.getParameter ("gain")->setValueNotifyingHost (0.0f);
        }

        void loadPreset (int index)
        {
            pfs::test::setParam (*this, "gain", bug == Bug::badPreset && index == 1 ? 2.0f : 0.5f);
            if (bug == Bug::badPreset && index == 1)
                bug = Bug::runaway;
        }

        const juce::String getName() const override { return "Tiny"; }
        void releaseResources() override {}
        double getTailLengthSeconds() const override { return 0.0; }
        bool acceptsMidi() const override { return false; }
        bool producesMidi() const override { return false; }
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        bool hasEditor() const override { return false; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}

    private:
        Bug bug;
        juce::AudioProcessorValueTreeState state;
        Buffer ring;
        std::unique_ptr<Buffer> scratch;
        juce::SmoothedValue<float> smoothGain, wet;
        int pos = 0;
        float mean = 0.0f, lastMode = 0.0f;
    };

    struct SilentLogger : juce::UnitTestRunner
    {
        void logMessage (const juce::String&) override {}
    };

    /** Runs the kit; returns "check: first message" for every failed check. */
    juce::StringArray failuresFor (Bug bug)
    {
        pfs::test::Config c;
        c.category = "check";
        c.create = [bug] { return std::make_unique<TinyEffect> (bug); };
        c.neutral = { { "unity", {} } };
        c.busy = { { "quieter", [] (auto& p) { pfs::test::setParam (p, "gain", 0.4f); } } };
        c.numPresets = [] (auto&) { return 2; };
        c.loadPreset = [] (auto& p, int i) { static_cast<TinyEffect&> (p).loadPreset (i); };

        pfs::test::ConformanceTests test (c);
        SilentLogger runner;
        runner.setAssertOnFailure (false);
        runner.runTests ({ &test });

        juce::StringArray failed;
        for (int i = 0; i < runner.getNumResults(); ++i)
            if (auto* r = runner.getResult (i); r->failures > 0)
                failed.add (r->subcategoryName + " | " + r->messages[0]);
        return failed;
    }
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;

    struct Case { Bug bug; const char* name; const char* expectedCheck; bool needsAllocationHook = false; };
    const Case cases[] = {
        { Bug::wrongLatency,          "reports the wrong latency",            "Latency:" },
        { Bug::lateLatency,           "reports latency only when playing",    "Latency:" },
        { Bug::unalignedBypass,       "bypass ignores latency",               "Bypass: output is" },
        { Bug::staleAudioAfterBypass, "old audio after bypass",               "Bypass: switching it while playing" },
        { Bug::clickingBypass,        "bypass clicks",                        "Bypass: switching it while the plugin" },
        { Bug::forgottenParameter,    "one parameter not saved",              "State: every parameter" },
        { Bug::crashesOnJunkState,    "junk state changes settings",          "State: every parameter" },
        { Bug::keepsNaN,              "one NaN breaks it for good",           "Bad input:" },
        { Bug::blockSizeDependent,    "sound depends on block size",          "Block sizes:" },
        { Bug::allocates,             "allocates in processBlock",            "Real-time safety: processing", true },
        { Bug::allocatesOnChange,     "allocates on a mode change",           "Real-time safety: changing", true },
        { Bug::clickingGain,          "gain jumps click",                     "Automation:" },
        { Bug::monoRefused,           "refuses mono",                         "Layouts" },
        { Bug::neverSilent,           "never goes silent",                    "Silence:" },
        { Bug::denormals,             "outputs denormals",                    "Silence:" },
        { Bug::runaway,               "runaway level",                        "Automation:" },
        { Bug::badPreset,             "one broken preset",                    "Presets:" },
    };

    int problems = 0;
    const auto good = failuresFor (Bug::none);
    std::printf ("%s  correct plugin passes\n", good.isEmpty() ? "ok  " : "FAIL");
    for (auto& f : good)
        std::printf ("        %s\n", f.toRawUTF8());
    problems += good.isEmpty() ? 0 : 1;

    const bool hook = pfs::test::ScopedAllocationCounter::isSupported();
    for (const auto& c : cases)
    {
        if (c.needsAllocationHook && ! hook)
        {
            std::printf ("skip  %s (no allocation hook here)\n", c.name);
            continue;
        }
        const auto failed = failuresFor (c.bug);
        bool caught = false;
        for (auto& f : failed)
            caught = caught || f.startsWith (c.expectedCheck);
        std::printf ("%s  %s -> %s\n", caught ? "ok  " : "FAIL", c.name,
                     failed.isEmpty() ? "nothing failed" : failed.joinIntoString ("; ").substring (0, 200).toRawUTF8());
        problems += caught ? 0 : 1;
    }
    std::printf ("\n%s\n", problems == 0 ? "TEST KIT OK" : "TEST KIT IS BROKEN");
    return problems == 0 ? 0 : 1;
}
