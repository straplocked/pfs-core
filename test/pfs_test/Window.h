/*
 * pfs_test - shared conformance tests for the plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <map>
#include <pfs_core/pfs_core.h>

namespace pfs::test
{

/** A scale setting and a screen of their own while it exists. */
struct TemporaryScreen
{
    explicit TemporaryScreen (juce::Rectangle<int> screen) : file (juce::File::createTempFile ("scale")), before (current())
    {
        use ({ file, screen });
    }
    ~TemporaryScreen()
    {
        use (before);
        file.deleteFile();
    }

private:
    struct Setup { juce::File file; juce::Rectangle<int> screen; };
    static Setup& current() { static Setup setup; return setup; }
    static void use (const Setup& setup)
    {
        current() = setup;
        ScaledEditor::setFileForTests (setup.file);
        ScaledEditor::setScreenForTests (setup.screen);
    }
    const juce::File file;
    const Setup before;
};

/**
 * Checks the window of a plugin whose editor is a pfs::ScaledEditor: bigger
 * text and controls change nothing but the size, and both sizes are kept.
 */
template <typename Processor>
class WindowTests : public juce::UnitTest
{
public:
    explicit WindowTests (const juce::String& category) : juce::UnitTest ("Window (pfs_test)", category) {}

    void runTest() override
    {
        testScales();
        testSizes();
        testSmallScreen();
        testMemory();
        testMenu();
    }

private:
    static constexpr int kHuge = 10000;

    struct Window
    {
        explicit Window (Processor& p) : base (p.createEditor()), editor (dynamic_cast<ScaledEditor&> (*base)) {}
        std::unique_ptr<juce::AudioProcessorEditor> base;
        ScaledEditor& editor;
        juce::Component& content() { return editor.getContent(); }
    };

    static void collect (juce::Component& parent, std::vector<juce::Rectangle<int>>& bounds)
    {
        for (auto* child : parent.getChildren())
        {
            bounds.push_back (child->getBounds());
            collect (*child, bounds);
        }
    }
    static std::vector<juce::Rectangle<int>> layoutOf (juce::Component& c)
    {
        std::vector<juce::Rectangle<int>> bounds;
        collect (c, bounds);
        return bounds;
    }

    void expectCovers (Window& w)
    {
        const auto drawn = w.editor.getLocalArea (&w.content(), w.content().getLocalBounds().toFloat());
        expect (drawn.getRight() >= (float) w.editor.getWidth() - 0.01f && drawn.getBottom() >= (float) w.editor.getHeight() - 0.01f,
                "The edge of the window is bare at " + juce::String (w.editor.getScale()) + " %");
    }

    void testScales()
    {
        beginTest ("Every scale keeps the layout and only enlarges it");
        const TemporaryScreen screen ({ kHuge, kHuge });
        const auto p = std::make_unique<Processor>();
        Window w (*p);
        expectEquals (w.editor.getScale(), 100);
        const auto size = w.editor.getLocalBounds();
        expect (w.content().getBounds() == size);
        const auto layout = layoutOf (w.content());
        expectGreaterThan ((int) layout.size(), 10);

        for (const int percent : ScaledEditor::kScales)
        {
            w.editor.setScale (percent);
            expectEquals (w.editor.getScale(), percent);
            expectEquals (w.editor.getWidth(), size.getWidth() * percent / 100);
            expectEquals (w.editor.getHeight(), size.getHeight() * percent / 100);
            expect (layoutOf (w.content()) == layout, "The layout changed at " + juce::String (percent) + " %");
            expectCovers (w);

            // A click lands on what is drawn there
            for (auto* child : w.content().getChildren())
                if (child->isVisible() && ! child->getBounds().isEmpty())
                {
                    const auto centre = child->getBounds().getCentre().toFloat();
                    const auto inWindow = w.editor.getLocalPoint (&w.content(), centre);
                    expectWithinAbsoluteError (inWindow.x, centre.x * (float) percent / 100.0f, 0.01f);
                    expectWithinAbsoluteError (inWindow.y, centre.y * (float) percent / 100.0f, 0.01f);
                }
        }
        w.editor.setScale (100);
        expect (w.editor.getLocalBounds() == size && w.content().getBounds() == size);
    }

    void testSizes()
    {
        beginTest ("Resizing by the host works at every scale");
        const TemporaryScreen screen ({ kHuge, kHuge });
        const auto p = std::make_unique<Processor>();
        Window w (*p);
        for (const int percent : ScaledEditor::kScales)
        {
            w.editor.setScale (percent);
            auto* limits = w.editor.getConstrainer();
            expect (limits != nullptr);
            for (int extra = 0; extra < 9; ++extra)
            {
                const juce::Rectangle<int> wanted (limits->getMinimumWidth() + 40 + extra, limits->getMinimumHeight() + 30 + extra);
                w.editor.setBoundsConstrained (wanted);
                expect (w.editor.getLocalBounds() == wanted);
                expectCovers (w);

                // The remembered size gives the same content again
                const auto chosen = w.editor.getChosenSize();
                expect (chosen == w.content().getLocalBounds().getBottomRight());
                w.editor.setContentSize (chosen.x, chosen.y);
                expect (w.editor.getChosenSize() == chosen && w.content().getLocalBounds().getBottomRight() == chosen);
            }
            // Never smaller than the layout allows
            w.editor.setBoundsConstrained ({ 10, 10 });
            const auto smallest = w.content().getLocalBounds();
            w.editor.setScale (100);
            w.editor.setBoundsConstrained ({ 10, 10 });
            expect (w.content().getLocalBounds() == smallest);
        }
    }

    void testSmallScreen()
    {
        beginTest ("A scale that does not fit on the screen gives way");
        const auto p = std::make_unique<Processor>();
        int leastWidth, leastHeight;
        const TemporaryScreen large ({ kHuge, kHuge });
        {
            Window w (*p);
            leastWidth = w.editor.getConstrainer()->getMinimumWidth();
            leastHeight = w.editor.getConstrainer()->getMinimumHeight();
            w.editor.setScale (200);
        }
        // Room for 150 %, not for more
        ScaledEditor::setScreenForTests ({ leastWidth * 3 / 2 + 30, leastHeight * 3 / 2 + 90 });
        {
            Window w (*p);
            expectEquals (w.editor.getScale(), 150);
            expectEquals (w.editor.getLargestScale(), 150);
            expect (w.editor.getWidth() <= leastWidth * 3 / 2 + 10 && w.editor.getHeight() <= leastHeight * 3 / 2 + 10);
            expectCovers (w);
        }
        ScaledEditor::setScreenForTests ({ 300, 200 });
        {
            Window w (*p);
            expectEquals (w.editor.getScale(), 100);
        }
        // Back on the large screen the choice and the size are still there
        ScaledEditor::setScreenForTests ({ kHuge, kHuge });
        Window w (*p);
        expectEquals (w.editor.getScale(), 200);
        expect (w.content().getWidth() == w.editor.getChosenSize().x);
    }

    void testMemory()
    {
        beginTest ("New windows open at the chosen scale, sessions at their size");
        const TemporaryScreen screen ({ kHuge, kHuge });
        juce::MemoryBlock session;
        juce::Point<int> size;
        {
            const auto p = std::make_unique<Processor>();
            Window w (*p);
            w.editor.setScale (150);
            const auto least = juce::Point<int> (w.editor.getConstrainer()->getMinimumWidth(), w.editor.getConstrainer()->getMinimumHeight());
            w.editor.setSize (least.x + 61, least.y + 47);
            size = w.content().getLocalBounds().getBottomRight();
            p->getStateInformation (session);
        }
        const auto p = std::make_unique<Processor>();
        {
            Window w (*p);
            expectEquals (w.editor.getScale(), 150);
        }
        p->setStateInformation (session.getData(), (int) session.getSize());
        {
            Window w (*p);
            expect (w.content().getLocalBounds().getBottomRight() == size, "The size was not kept");
            w.editor.setScale (100);
            expect (w.editor.getLocalBounds().getBottomRight() == size);
        }
    }

    void testMenu()
    {
        beginTest ("The View menu sets sizes and scales");
        const TemporaryScreen screen ({ 1512, 982 });       // a 14 inch MacBook Pro
        const auto p = std::make_unique<Processor>();
        Window w (*p);
        juce::PopupMenu menu;
        w.editor.addViewItems (menu, { { "Test size", 1000, 600 } });
        std::map<juce::String, juce::PopupMenu::Item> items;
        for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
            items[it.getItem().text] = it.getItem();

        expect (items.count ("100 %") == 1 && items["100 %"].isTicked && items["125 %"].isEnabled && ! items["200 %"].isEnabled);
        items["Test size"].action();
        expect (w.content().getWidth() == 1000 && w.content().getHeight() == 600);
        items["125 %"].action();
        expect (w.editor.getScale() == 125 && w.editor.getWidth() == 1250 && w.editor.getHeight() == 750);
        items["Fill the screen"].action();
        expectWithinAbsoluteError (w.editor.getWidth(), 1492, 2);
        expectWithinAbsoluteError (w.editor.getHeight(), 902, 2);
        w.editor.setScale (100);
    }

};

} // namespace pfs::test
