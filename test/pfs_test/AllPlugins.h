/*
 * pfs_test - shared conformance tests for the plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "Window.h"

namespace pfs::test
{

/**
 * Checks that a plugin can be seen and changed from the windows of others, and
 * that its own window shows them. The processor needs getTrackLink(),
 * getSettingsPublisher(), getUndoManager() and getAPVTS(), its editor
 * addAllPlugins().
 */
template <typename Processor>
class AllPluginsTests : public juce::UnitTest
{
public:
    explicit AllPluginsTests (const juce::String& plugin) : juce::UnitTest ("All plugins (pfs_test)", plugin) {}

    void runTest() override
    {
        testSettings();
        testWindow();
        testState();
    }

private:
    static void name (Processor& p, const juce::String& track)
    {
        juce::AudioProcessor::TrackProperties properties;
        properties.name = track;
        p.updateTrackProperties (properties);
    }

    void testSettings()
    {
        beginTest ("Another window reads and changes every setting");
        const auto p = std::make_unique<Processor>();
        SettingsSession session;
        const auto id = p->getTrackLink().getId();
        const auto pump = [&] { session.update(); p->getSettingsPublisher().update(); session.update(); };
        pump();
        expect (session.find (id) != nullptr, "the plugin is not listed");
        if (session.find (id) == nullptr)
            return;
        const auto state = session.find (id)->state;

        int numRanged = 0;
        for (auto* parameter : p->getParameters())
            numRanged += dynamic_cast<juce::RangedAudioParameter*> (parameter) != nullptr ? 1 : 0;
        expectEquals ((int) session.getValues (id).count, numRanged);
        expect (p->getVST3ClientExtensions() != nullptr, "the host can't tell the place of the track");
        expect (! session.getPresets (id).empty());

        expectGreaterThan ((int) state.numControls, 2);
        for (uint32_t i = 0; i < state.numControls; ++i)
        {
            const auto& control = state.controls[i];
            const auto label = link::fromChars (control.name);
            expect (label.isNotEmpty() && link::fromChars (control.text).isNotEmpty(), "control " + juce::String (i) + " has no text");
            auto* parameter = findParameter (*p, control.parameter);
            expect (parameter != nullptr, label + ": no such parameter");
            if (parameter == nullptr)
                continue;

            // One edit is one undo step
            const float before = parameter->getValue();
            session.setNormalised (id, control.parameter, before > 0.5f ? 0.0f : 1.0f);
            session.endGesture (id);
            pump();
            expect (std::abs (parameter->getValue() - before) > 0.3f, label + " did not move");
            expect (std::abs (session.find (id)->state.controls[i].normalised - before) > 0.3f, label + " was not published");
            session.send (id, { link::SettingsCommand::undo, 0, 0.0f, 0.0f });
            pump();
            expectWithinAbsoluteError (parameter->getValue(), before, 0.001f, label + " was not undone");
        }

        expect (state.bypassParameter != 0);
        session.setValue (id, state.bypassParameter, 1.0f);
        session.endGesture (id);
        pump();
        expectEquals ((int) session.find (id)->state.bypassed, 1);
        auto* bypass = p->getBypassParameter();
        expect (bypass != nullptr && bypass->getValue() > 0.5f, "not the host's bypass");
    }

    static juce::RangedAudioParameter* findParameter (Processor& p, uint32_t hash)
    {
        for (auto* parameter : p.getParameters())
            if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (parameter); ranged != nullptr && link::hashOf (ranged->getParameterID()) == hash)
                return ranged;
        return nullptr;
    }

    void testWindow()
    {
        beginTest ("The window shows all plugins in place of its own controls");
        const TemporaryScreen screen ({ 10000, 10000 });
        const auto a = std::make_unique<Processor>(), b = std::make_unique<Processor>();
        name (*a, "Vocal");
        name (*b, "Bass");
        std::unique_ptr<juce::AudioProcessorEditor> base (a->createEditor());
        auto& editor = dynamic_cast<ScaledEditor&> (*base);
        auto* panel = editor.getAllPlugins();
        expect (panel != nullptr && ! panel->isVisible());
        if (panel == nullptr)
            return;

        auto* button = dynamic_cast<juce::Button*> (findChild (editor, "header.all"));
        expect (button != nullptr && ! button->getBounds().isEmpty(), "no button");
        const auto size = editor.getLocalBounds();
        editor.showAllPlugins (true);
        expect (panel->isVisible() && editor.getLocalBounds() == size);
        expect (button != nullptr && button->getToggleState());

        for (int i = 0; i < 100 && panel->getCards().size() < 2; ++i)
        {
            for (auto* p : { a.get(), b.get() })
                p->getSettingsPublisher().update();
            panel->refresh();
            juce::Thread::sleep (10);
        }
        const auto cards = panel->getCards();
        expectEquals ((int) cards.size(), 2);
        for (const auto& card : cards)
            expect (AllPluginsPanel::nameOf (card.kind) != "Plugin", "the window does not know this kind");
        for (int cardSize = 0; cardSize < AllPluginsPanel::kNumSizes; ++cardSize)
        {
            panel->setSize (cardSize);
            panel->refresh();
            expect (editor.createComponentSnapshot (editor.getLocalBounds()).isValid());
        }
        for (const char* id : { "all.filter", "all.kind", "all.size", "all.close" })
            expect (findChild (editor, id) != nullptr);

        // The smallest window has room for the button and for the panel
        editor.setBoundsConstrained ({ 10, 10 });
        expect (panel->isVisible() && panel->getHeight() > 300);
        expectLessOrEqual (panel->getBottom(), editor.getContent().getHeight());
        editor.showAllPlugins (false);
        expect (! panel->isVisible());
    }

    static juce::Component* findChild (juce::Component& parent, const juce::String& id)
    {
        for (auto* child : parent.getChildren())
        {
            if (child->getComponentID() == id)
                return child;
            if (auto* found = findChild (*child, id))
                return found;
        }
        return nullptr;
    }

    void testState()
    {
        beginTest ("How the window looks is saved with the session");
        const auto a = std::make_unique<Processor>(), b = std::make_unique<Processor>();
        auto& overview = a->getTrackLink().overview;
        overview.open = true;
        overview.size = 3;
        overview.pinned = { "Vocal", "Bass, low" };
        juce::MemoryBlock state;
        a->getStateInformation (state);
        b->setStateInformation (state.getData(), (int) state.getSize());
        const auto& restored = b->getTrackLink().overview;
        expect (restored.open && restored.size == 3 && restored.pinned == overview.pinned);

        const TemporaryScreen screen ({ 10000, 10000 });
        const std::unique_ptr<juce::AudioProcessorEditor> editor (b->createEditor());
        auto* panel = dynamic_cast<ScaledEditor&> (*editor).getAllPlugins();
        expect (panel != nullptr && panel->isVisible());
    }
};

} // namespace pfs::test
