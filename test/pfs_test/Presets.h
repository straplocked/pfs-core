/*
 * pfs_test - shared conformance tests for the plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "Host.h"
#include <pfs_core/pfs_core.h>
#include <set>

namespace pfs::test
{

/** Gives the presets a folder of their own while it exists. Every test program
    needs one in main(), so that it never touches the presets of its user. The size of text and
    controls that the user chose is kept away in the same way. */
struct TemporaryPresetFolder
{
    TemporaryPresetFolder() : folder (juce::File::createTempFile ("presets")), before (current())
    {
        use (folder);
    }
    ~TemporaryPresetFolder()
    {
        use (before);
        folder.deleteRecursively();
    }

    const juce::File folder;

private:
    static juce::File& current()
    {
        static juce::File file;
        return file;
    }
    static void use (const juce::File& file)
    {
        current() = file;
        PresetLibrary::setFolderForTests (file);
        ScaledEditor::setFileForTests (file == juce::File() ? file : file.getChildFile ("scale.txt"));
    }
    const juce::File before;
};

/**
 * Checks the presets of a plugin, and that they can be saved, shared and
 * loaded. The processor needs getPresetManager() (a pfs::PresetLibrary) and
 * getAPVTS(). `soundParameter` is a control that a preset stores. A preset may
 * be meant to stay silent without notes, such as a gate that is played over
 * MIDI: `mayBeSilent` names those.
 */
template <typename Processor>
class PresetTests : public juce::UnitTest
{
public:
    PresetTests (const juce::String& category, const juce::String& soundParameter, const juce::StringArray& mayBeSilent = {})
        : juce::UnitTest ("Presets (pfs_test)", category), control (soundParameter), silentPresets (mayBeSilent) {}

    void runTest() override
    {
        testFactoryPresets();
        if (std::make_unique<Processor>()->getTotalNumInputChannels() > 0)     // instruments need notes: test their levels in the plugin
            testFactoryLevels();
        testSaving();
        testSharing();
        testForeignFiles();
        testSession();
        testDefaults();
        testProgramChange();
        testDropOnEditor();
    }

private:
    const juce::String control;
    const juce::StringArray silentPresets;

    static PresetLibrary& presetsOf (Processor& p) { return p.getPresetManager(); }
    float read (Processor& p) const                { return findParam (p, control)->getValue(); }
    void write (Processor& p, float v) const       { findParam (p, control)->setValueNotifyingHost (v); }

    static std::vector<float> readAll (Processor& p)
    {
        std::vector<float> values;
        for (auto* parameter : p.getParameters())
            values.push_back (parameter->getValue());
        return values;
    }

    static int countFactory (PresetLibrary& presets) { return (int) presets.getAllPresets().size() - presets.getNumUserPresets(); }

    //==========================================================================
    void testFactoryPresets()
    {
        beginTest ("Factory presets are complete and use valid settings");
        const TemporaryPresetFolder folder;
        const auto pOwner = std::make_unique<Processor>();
        auto& p = *pOwner;
        auto& presets = presetsOf (p);
        std::set<juce::String> names;
        for (const auto& preset : presets.getAllPresets())
        {
            expect (names.insert (preset.name.toLowerCase()).second, "two presets called " + preset.name);
            expect (preset.hint.isNotEmpty() && preset.category.isNotEmpty(), preset.name + " lacks a hint or a category");
            expect (preset.hint.length() <= 130, "The hint of " + preset.name + " does not fit in the browser");
            std::set<juce::String> ids;
            for (const auto& [id, value] : preset.values)
            {
                auto* parameter = p.getAPVTS().getParameter (id);
                expect (ids.insert (id).second, preset.name + " sets " + id + " twice");
                if (parameter == nullptr)
                {
                    expect (false, preset.name + ": no parameter " + id);
                    continue;
                }
                const auto& range = parameter->getNormalisableRange();
                expect (value >= range.start - 1.0e-4f && value <= range.end + 1.0e-4f, preset.name + ": " + id + " is out of range");
            }
        }
        for (int i = 0; i < countFactory (presets); ++i)
        {
            presets.applyPreset (i);
            expectEquals (presets.getCurrentPresetIndex(), i);
            expect (! presets.isModified());
        }
        logMessage (juce::String (countFactory (presets)) + " factory presets");
    }

    /** Hits on top of a chord and some noise, at the level of a mixed track. */
    static Buffer makeMusic (double rate)
    {
        const int length = (int) (4.0 * rate);
        Buffer b (4, length);       // the last two are for a sidechain, which stays silent
        b.clear();
        juce::Random random (1);
        const double w = juce::MathConstants<double>::twoPi / rate;
        float low = 0.0f;
        for (int i = 0; i < length; ++i)
        {
            const double t = i / rate;
            const double beat = std::fmod (t, 0.5);
            const double hit = std::exp (-beat * 14.0);
            const double kick = 0.5 * hit * std::sin (w * i * 60.0);
            const double chord = 0.05 * (std::sin (w * i * 110.0) + std::sin (w * i * 330.0) + std::sin (w * i * 880.0) + 0.5 * std::sin (w * i * 2640.0));
            const float noise = random.nextFloat() * 2.0f - 1.0f;
            low += 0.2f * (noise - low);
            const double hiss = 0.15 * hit * noise + 0.04 * low;
            const double shared = kick + chord + 0.7 * hiss;
            b.setSample (0, i, (float) (shared + 0.3 * hiss));
            b.setSample (1, i, (float) (shared - 0.3 * hiss));
        }
        return b;
    }

    static double levelDb (const Buffer& b, int from)
    {
        double sum = 0.0;
        for (int ch = 0; ch < 2; ++ch)
            sum += juce::square ((double) b.getRMSLevel (ch, from, b.getNumSamples() - from));
        return toDb (std::sqrt (0.5 * sum));
    }

    void testFactoryLevels()
    {
        beginTest ("Factory presets neither blast nor mute");
        constexpr double rate = 48000.0;
        const auto music = makeMusic (rate);
        const TemporaryPresetFolder folder;
        const int from = (int) rate;
        const double before = levelDb (music, from);
        const auto counterOwner = std::make_unique<Processor>();
        auto& counter = *counterOwner;
        const bool list = juce::SystemStats::getEnvironmentVariable ("PFS_LIST_PRESETS", {}).isNotEmpty();
        for (int i = 0; i < countFactory (presetsOf (counter)); ++i)
        {
            Host host (std::make_unique<Processor>());
            host.proc->setNonRealtime (true);
            auto& presets = presetsOf (static_cast<Processor&> (*host.proc));
            presets.applyPreset (i);
            host.prepare (rate, 512);
            const auto out = host.run (music);
            const auto& preset = presets.getAllPresets()[(size_t) i];
            const double change = levelDb (out, from) - before, peak = toDb (out.getMagnitude (from, out.getNumSamples() - from));
            expect (allFinite (out), preset.name);
            // Effects such as a telephone take most of the sound away
            expect (change < 12.0 && (change > -30.0 || silentPresets.contains (preset.name)), preset.name + " changes the level by " + juce::String (change, 1) + " dB");
            expect (peak < 9.0, preset.name + " peaks at " + juce::String (peak, 1) + " dB");
            if (list)
                logMessage (preset.category + " | " + preset.name + " | " + juce::String (change, 1) + " dB | peak " + juce::String (peak, 1));
        }
    }

    //==========================================================================
    void testSaving()
    {
        beginTest ("Save, change, rename and delete a preset");
        const TemporaryPresetFolder folder;
        const auto pOwner = std::make_unique<Processor>();
        auto& p = *pOwner;
        auto& presets = presetsOf (p);
        const int factory = countFactory (presets);
        expectEquals (presets.getNumUserPresets(), 0);

        write (p, 0.3f);
        expect (presets.saveCurrentAsPreset ("Mine / 1", "Guitars"));
        expectEquals (presets.getCurrentPresetName(), juce::String ("Mine / 1"));
        expect (! presets.isModified());
        write (p, 0.8f);
        expect (presets.isModified());

        expect (! presets.saveCurrentAsPreset ("  "), "a name is needed");
        expect (presets.saveCurrentAsPreset ("Second"));
        expectEquals (presets.getNumUserPresets(), 2);

        presets.applyPreset (presets.findUserPreset ("mine / 1"));
        expectWithinAbsoluteError (read (p), 0.3f, 0.01f);
        expectEquals (presets.getAllPresets()[(size_t) presets.getCurrentPresetIndex()].category, juce::String ("Guitars"));

        write (p, 0.5f);
        expect (presets.saveCurrentAsPreset ("Mine / 1", "Guitars"), "saves over itself");
        expectEquals (presets.getNumUserPresets(), 2);

        const int mine = presets.findUserPreset ("Mine / 1");
        expect (! presets.renameUserPreset (mine, "Second", "User"), "the name is taken");
        expect (presets.renameUserPreset (mine, "Better", "Bass"));
        expectEquals (presets.getCurrentPresetName(), juce::String ("Better"), "still the current one");
        expect (presets.findUserPreset ("Mine / 1") < 0);

        // Another instance sees the same presets
        const auto otherOwner = std::make_unique<Processor>();
        auto& other = *otherOwner;
        presetsOf (other).applyPreset (presetsOf (other).findUserPreset ("Better"));
        expectWithinAbsoluteError (read (other), 0.5f, 0.01f);

        expect (! presets.deleteUserPreset (0), "factory presets stay");
        expect (presets.deleteUserPreset (presets.findUserPreset ("Better")));
        expectEquals (presets.getCurrentPresetName(), juce::String ("Init"));
        expectWithinAbsoluteError (read (p), 0.5f, 0.01f, "deleting leaves the sound alone");
        expectEquals ((int) presets.getAllPresets().size(), factory + 1);

        // A user preset may have the name of a factory preset
        const auto taken = presets.getAllPresets()[0].name;
        write (p, 0.2f);
        expect (presets.saveCurrentAsPreset (taken));
        expect (presets.getCurrentPresetIndex() >= factory);
        write (p, 0.9f);
        presets.applyPreset (presets.findUserPreset (taken));
        expectWithinAbsoluteError (read (p), 0.2f, 0.01f);

        presets.applyInit();
        expectWithinAbsoluteError (read (p), findParam (p, control)->getDefaultValue(), 1.0e-4f);
        expectEquals (presets.getCurrentPresetIndex(), -1);

        // Stepping visits every preset once and comes back
        std::set<int> visited;
        for (size_t i = 0; i < presets.getAllPresets().size(); ++i)
        {
            presets.nextPreset();
            visited.insert (presets.getCurrentPresetIndex());
        }
        expectEquals (visited.size(), presets.getAllPresets().size());
        const int last = presets.getCurrentPresetIndex();
        presets.nextPreset();
        presets.previousPreset();
        expectEquals (presets.getCurrentPresetIndex(), last);
    }

    void testSharing()
    {
        beginTest ("Export and import, without touching the sound");
        const TemporaryPresetFolder shared;
        const auto single = shared.folder.getChildFile ("One.json"), bank = shared.folder.getChildFile ("Bank.json"),
                   now = shared.folder.getChildFile ("Now.json");
        shared.folder.createDirectory();
        juce::File oldStyle;
        {
            const auto pOwner = std::make_unique<Processor>();
            auto& p = *pOwner;
            auto& presets = presetsOf (p);
            for (const auto& [name, value] : { std::pair<const char*, float> { "Low", 0.2f }, { "Middle", 0.5f }, { "High", 0.9f } })
            {
                write (p, value);
                expect (presets.saveCurrentAsPreset (name, "Shared"));
            }
            write (p, 0.7f);
            const auto before = readAll (p);
            expect (presets.exportPresets ({ presets.findUserPreset ("Low") }, single));
            expect (presets.exportAllUserPresets (bank));
            expect (presets.exportCurrentSettings ("Now", now));
            expect (readAll (p) == before, "exporting leaves the sound alone");
            oldStyle = presets.getAllPresets()[(size_t) presets.findUserPreset ("Middle")].sourceFile;
        }

        const TemporaryPresetFolder mine;
        const auto pOwner = std::make_unique<Processor>();
        auto& p = *pOwner;
        auto& presets = presetsOf (p);
        write (p, 0.4f);
        const auto before = readAll (p);
        auto result = presets.importFiles ({ single });
        expectEquals (result.added.size(), 1);
        expectEquals (result.describe(), juce::String ("Added \"Low\" to your presets."));
        result = presets.importFiles ({ bank, now });
        expectEquals (result.added.size(), 3, result.describe());
        expectEquals (result.alreadyThere, 1);
        expectEquals (presets.importFiles ({ bank }).added.size(), 0, "nothing twice");
        expectEquals (presets.importFiles ({ oldStyle }).alreadyThere, 1, "files from the preset folder");
        expect (readAll (p) == before, "importing leaves the sound alone");
        expect (presets.getCurrentPresetName() == "Init");

        for (const auto& [name, value] : { std::pair<const char*, float> { "Low", 0.2f }, { "Middle", 0.5f }, { "High", 0.9f }, { "Now", 0.7f } })
        {
            presets.applyPreset (presets.findUserPreset (name));
            expectWithinAbsoluteError (read (p), value, 0.01f, name);
        }
        expectEquals (presets.getAllPresets()[(size_t) presets.findUserPreset ("Low")].category, juce::String ("Shared"));

        // Another sound of the same name gets a new one
        write (p, 0.33f);
        expect (presets.exportCurrentSettings ("Low", single));
        result = presets.importFiles ({ single });
        expectEquals (result.added.joinIntoString (","), juce::String ("Low 2"));
        expectEquals (presets.importFiles ({ single }).alreadyThere, 1);

        // A whole folder, and factory presets
        expect (presets.exportPresets ({ 0, 1 }, bank));
        expectEquals (presets.importFiles ({ shared.folder }).added.size(), 2, "the two factory presets are new");
        presets.applyPreset (0);
        const auto original = readAll (p);
        write (p, 0.61f);
        presets.applyPreset (presets.findUserPreset (presets.getAllPresets()[0].name));
        const auto imported = readAll (p);
        for (size_t i = 0; i < original.size(); ++i)
            expectWithinAbsoluteError (imported[i], original[i], 1.0e-4f, paramId (*p.getParameters()[(int) i]));
    }

    void testForeignFiles()
    {
        beginTest ("Files that are not presets");
        const TemporaryPresetFolder folder;
        folder.folder.createDirectory();
        const auto file = [&] (const char* name, const juce::String& text)
        {
            const auto f = folder.folder.getChildFile (name);
            f.replaceWithText (text);
            return f;
        };
        const auto pOwner = std::make_unique<Processor>();
        auto& p = *pOwner;
        auto& presets = presetsOf (p);
        const auto before = readAll (p);
        const auto refuse = [&] (const juce::File& f, const juce::String& wording)
        {
            const auto result = presets.importFiles ({ f });
            expectEquals (result.added.size(), 0, f.getFileName());
            expectEquals (result.problems.size(), 1, f.getFileName());
            expect (result.describe().contains (wording), result.describe());
        };
        refuse (file ("a.json", "{ \"format\": \"AdvancedOther\", \"name\": \"X\", \"parameters\": { \"mix\": 1 } }"), "Advanced Other");
        refuse (file ("b.xml", "<AdvancedOtherPreset name=\"X\"><ParameterState/></AdvancedOtherPreset>"), "Advanced Other");
        refuse (file ("c.json", "{ \"hello\": [1, 2"), "is not an");
        refuse (file ("d.json", "[1, 2, 3]"), "is not an");
        refuse (file ("e.xml", "<svg/>"), "is not an");
        refuse (file ("f.json", ""), "is not an");
        refuse (folder.folder.getChildFile ("missing.json"), "could not be read");
        refuse (file ("g.json", "{ \"format\": \"" + presets.getInfo().format + "\", \"parameters\": { \"no_such\": 1 } }"), "is not an");
        expectEquals (presets.getNumUserPresets(), 0);

        // Broken numbers do not reach the controls
        const auto weird = file ("h.json", "{ \"format\": \"" + presets.getInfo().format + "\", \"name\": \"W\", \"version\": 99, \"parameters\": { \""
                                               + control + "\": 1e99 } }");
        presets.importFiles ({ weird });
        presets.applyPreset (presets.findUserPreset ("W"));
        for (const float v : readAll (p))
            expect (v >= 0.0f && v <= 1.0f);
        presets.applyInit();
        expect (readAll (p) == before);

        // A preset that was deleted behind our back
        expect (presets.saveCurrentAsPreset ("Gone"));
        const int gone = presets.findUserPreset ("Gone");
        presets.getAllPresets()[(size_t) gone].sourceFile.deleteFile();
        write (p, 0.77f);
        const float value = read (p);
        presets.applyPreset (gone);
        expectEquals (read (p), value);
        presets.rescanUserPresets();
        expect (presets.findUserPreset ("Gone") < 0);
    }

    //==========================================================================
    void testSession()
    {
        beginTest ("The session remembers the preset");
        const TemporaryPresetFolder folder;
        const auto aOwner = std::make_unique<Processor>();
        auto& a = *aOwner;
        presetsOf (a).applyPreset (2);
        juce::MemoryBlock saved, changed;
        a.getStateInformation (saved);
        write (a, read (a) > 0.5f ? 0.1f : 0.9f);
        a.getStateInformation (changed);

        const auto bOwner = std::make_unique<Processor>();

        auto& b = *bOwner;
        presetsOf (b).applyPreset (1);
        b.setStateInformation (saved.getData(), (int) saved.getSize());
        expectEquals (presetsOf (b).getCurrentPresetIndex(), 2);
        expect (! presetsOf (b).isModified());
        b.setStateInformation (changed.getData(), (int) changed.getSize());
        expectEquals (presetsOf (b).getCurrentPresetIndex(), 2);
        expect (presetsOf (b).isModified());

        const auto freshOwner = std::make_unique<Processor>();

        auto& fresh = *freshOwner;
        juce::MemoryBlock none;
        fresh.getStateInformation (none);
        b.setStateInformation (none.getData(), (int) none.getSize());
        expectEquals (presetsOf (b).getCurrentPresetName(), juce::String ("Init"));
    }

    void testDefaults()
    {
        beginTest ("Settings for new instances");
        const TemporaryPresetFolder folder;
        const float usual = findParam (*std::make_unique<Processor>(), control)->getValue();
        {
            const auto pOwner = std::make_unique<Processor>();
            auto& p = *pOwner;
            write (p, 0.3f);
            expect (presetsOf (p).saveUserDefault());
        }
        {
            const auto pOwner = std::make_unique<Processor>();
            auto& p = *pOwner;
            expectWithinAbsoluteError (read (p), 0.3f, 0.01f);
            expectEquals (presetsOf (p).getNumUserPresets(), 0, "it is not in the list");
            presetsOf (p).clearUserDefault();
        }
        const auto pOwner = std::make_unique<Processor>();
        auto& p = *pOwner;
        expectEquals (read (p), usual);
    }

    void testProgramChange()
    {
        const TemporaryPresetFolder folder;
        const auto pOwner = std::make_unique<Processor>();
        auto& p = *pOwner;
        auto& presets = presetsOf (p);
        auto* programs = presets.getProgramChange();
        if (programs == nullptr)
            return;

        beginTest ("MIDI program change");
        p.setPlayConfigDetails (p.getTotalNumInputChannels(), p.getTotalNumOutputChannels(), 48000.0, 512);
        p.prepareToPlay (48000.0, 512);
        juce::AudioBuffer<float> audio (juce::jmax (p.getTotalNumInputChannels(), p.getTotalNumOutputChannels()), 512);
        const auto send = [&] (int program)
        {
            audio.clear();
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::programChange (3, program), 100);
            p.processBlock (audio, midi);
        };

        expect (! programs->isOn(), "off in a fresh plugin");
        send (4);
        programs->setOn (true);
        programs->update();
        expectEquals (presets.getCurrentPresetIndex(), -1);

        send (4);
        expectEquals (presets.getCurrentPresetIndex(), -1, "not on the audio thread");
        programs->update();
        expectEquals (presets.getCurrentPresetIndex(), 4);
        send (0);
        send (7);
        programs->update();
        expectEquals (presets.getCurrentPresetIndex(), 7, "the last one counts");

        // The same program again brings back the sound of the preset
        write (p, read (p) > 0.5f ? 0.1f : 0.9f);
        expect (presets.isModified());
        send (7);
        programs->update();
        expect (! presets.isModified());

        // The user's own list
        for (const auto* name : { "10 Outro", "2 Verse", "1 Intro" })
            expect (presets.saveCurrentAsPreset (name, "Programs"));
        const auto expectProgram = [&] (int program, const juce::String& name)
        {
            send (program);
            programs->update();
            expectEquals (presets.getCurrentPresetName(), name);
        };
        expectProgram (0, "1 Intro");
        expectProgram (2, "10 Outro");
        expectProgram (1, "2 Verse");
        expectProgram (3, "2 Verse");     // there is none
        expectEquals (programs->getName (0), juce::String ("1 Intro"));
        expectEquals (programs->getName (90), juce::String());

        // VST3 hosts call this instead
        p.setCurrentProgram (2);
        programs->update();
        expectEquals (presets.getCurrentPresetName(), juce::String ("10 Outro"));
        expectEquals (p.getCurrentProgram(), 2);
        expectEquals (programs->getNumPrograms (juce::AudioProcessor::wrapperType_VST3), 128);
        expectEquals (programs->getNumPrograms (juce::AudioProcessor::wrapperType_AudioUnit), 1);

        // The session keeps the switch
        juce::MemoryBlock state;
        p.getStateInformation (state);
        const auto otherOwner = std::make_unique<Processor>();
        otherOwner->setStateInformation (state.getData(), (int) state.getSize());
        auto* others = presetsOf (*otherOwner).getProgramChange();
        expect (others->isOn());
        expectEquals (otherOwner->getCurrentProgram(), 2);
        others->update();
        expectEquals (presetsOf (*otherOwner).getCurrentPresetName(), juce::String ("10 Outro"));
    }

    void testDropOnEditor()
    {
        beginTest ("Dropping files on the window");
        const TemporaryPresetFolder folder;
        folder.folder.createDirectory();
        const auto file = folder.folder.getChildFile ("Dropped.json");
        const auto pOwner = std::make_unique<Processor>();
        auto& p = *pOwner;
        write (p, 0.3f);
        expect (presetsOf (p).exportCurrentSettings ("Dropped", file));
        const std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditorIfNeeded());
        auto* target = dynamic_cast<juce::FileDragAndDropTarget*> (editor.get());
        expect (target != nullptr);
        if (target == nullptr)
            return;
        expect (! target->isInterestedInFileDrag ({ "/tmp/song.wav" }));
        expect (target->isInterestedInFileDrag ({ file.getFullPathName() }));
        target->filesDropped ({ file.getFullPathName() }, 10, 10);
        expect (presetsOf (p).findUserPreset ("Dropped") >= 0);
        p.editorBeingDeleted (editor.get());
    }
};

} // namespace pfs::test
