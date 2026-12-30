/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

namespace pfs
{

/**
 * A plugin window whose text and controls can be made bigger.
 *
 * Everything lives in `content`, which is laid out and painted at 100 % and
 * then drawn larger. The host only sees a window of another size: it may scale
 * the editor itself, so the editor's own transform is left alone.
 *
 * Plugins add their components to `content`, implement paintContent() and
 * layoutContent() in place of paint() and resized(), and use the size
 * functions below, which are all in 100 % units.
 *
 * The scale belongs to the person and the screen, not to the session: it is one
 * setting for all Advanced plugins on this computer. Where a scale would not
 * fit on the screen, the largest one that fits is used.
 */
class ScaledEditor : public juce::AudioProcessorEditor
{
public:
    static constexpr int kScales[] = { 100, 125, 150, 175, 200 };   // per cent

    explicit ScaledEditor (juce::AudioProcessor&);

    /** Changes the scale and remembers it. Values between the steps go to the one below. */
    void setScale (int percent);
    /** What is in use now; less than the chosen scale if that does not fit. */
    int getScale() const { return currentScale; }
    int getLargestScale() const;

    juce::Component& getContent() { return content; }     // for tests

    /** The size the window was given, also while a large scale leaves less room. Save this one. */
    juce::Point<int> getChosenSize() const { return chosen; }
    void setContentSize (int width, int height);
    void setContentLimits (int minWidth, int minHeight, int maxWidth, int maxHeight);
    /** As large as the screen allows, with room for the host's window frame. */
    void fillScreen();

    struct NamedSize { const char* name; int width, height; };
    /** Adds the window sizes and the scales to a menu. */
    void addViewItems (juce::PopupMenu&, std::initializer_list<NamedSize> sizes);

    //==========================================================================
    /** Lets this window show the plugins of all tracks in place of its own
        controls, below the header. `button` opens and closes it. Call at the end
        of the constructor, after the help overlay was added. */
    void addAllPlugins (TrackLink&, ClashColours, juce::TextButton& button, juce::Component& header, juce::Component& helpOverlay);
    void showAllPlugins (bool show);
    AllPluginsPanel* getAllPlugins() const { return allPlugins.get(); }

    void resized() final;

    /** Tests keep the setting in a file of their own, on a screen of a known size. */
    static void setFileForTests (const juce::File& file) { testFile() = file; }
    static void setScreenForTests (juce::Rectangle<int> screen) { testScreen() = screen; }

protected:
    virtual void paintContent (juce::Graphics&) = 0;
    virtual void layoutContent() = 0;
    /** A size picked in the menu. Plugins with a compact view leave it here. */
    virtual void sizePicked (int width, int height) { setContentSize (width, height); }

private:
    struct Content : juce::Component
    {
        explicit Content (ScaledEditor& e) : owner (e) {}
        void paint (juce::Graphics& g) override { owner.paintContent (g); }
        void resized() override                 { owner.layoutContent(); owner.layoutAllPlugins(); }
        ScaledEditor& owner;
    };

protected:
    Content content;

private:
    static juce::File& testFile()             { static juce::File file; return file; }
    static juce::Rectangle<int>& testScreen() { static juce::Rectangle<int> screen; return screen; }
    static juce::File getSettingFile();
    static int stepFor (int percent);

    juce::Rectangle<int> getScreen() const;
    juce::Point<int> fit (juce::Point<int> size) const;
    int toWindow (int contentUnits) const;
    void applyScale();
    void applySize();
    void layoutAllPlugins();

    static constexpr int kSmallestForAllPlugins = 420;      // height
    std::unique_ptr<AllPluginsPanel> allPlugins;
    juce::Component::SafePointer<juce::TextButton> allPluginsButton;
    juce::Component::SafePointer<juce::Component> allPluginsHeader;
    TrackLink* allPluginsLink = nullptr;

    int wantedScale = 100, currentScale = 100;
    juce::Point<int> chosen;
    juce::Point<int> smallest { 1, 1 }, largest { 0x3fff, 0x3fff };
    bool resizing = false;          // by this class, not by the host or the person

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ScaledEditor)
};

} // namespace pfs
