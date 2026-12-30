/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

namespace pfs
{

ScaledEditor::ScaledEditor (juce::AudioProcessor& p)
    : juce::AudioProcessorEditor (p), content (*this)
{
    addAndMakeVisible (content);
    if (const auto file = getSettingFile(); file.existsAsFile())
        wantedScale = stepFor (file.loadFileAsString().getIntValue());
}

juce::File ScaledEditor::getSettingFile()
{
    if (testFile() != juce::File())
        return testFile();
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
              #if JUCE_MAC
               .getChildFile ("Application Support")
              #endif
               .getChildFile ("Advanced Plugins")
               .getChildFile ("scale.txt");
}

int ScaledEditor::stepFor (int percent)
{
    int step = kScales[0];
    for (const int s : kScales)
        if (s <= percent)
            step = s;
    return step;
}

//==============================================================================
// Rounded down here and up in resized(), so that a size survives the round trip
// and the content always covers the whole window.
int ScaledEditor::toWindow (int contentUnits) const { return contentUnits * currentScale / 100; }

void ScaledEditor::resized()
{
    const auto toContent = [this] (int pixels) { return (pixels * 100 + currentScale - 1) / currentScale; };
    const juce::Rectangle<int> area (toContent (getWidth()), toContent (getHeight()));
    if (! resizing)
        chosen = area.getBottomRight();
    content.setBounds (area);
}

juce::Rectangle<int> ScaledEditor::getScreen() const
{
    if (! testScreen().isEmpty())
        return testScreen();

    const auto& displays = juce::Desktop::getInstance().getDisplays();
    if (isShowing())
        if (const auto* display = displays.getDisplayForRect (getScreenBounds()))
            return display->userBounds.toNearestInt();

    // Not open yet: it may appear on any of them
    juce::Rectangle<int> screen;
    for (const auto& display : displays.displays)
        if (display.userBounds.getWidth() > screen.getWidth())
            screen = display.userBounds.toNearestInt();
    return screen;
}

juce::Point<int> ScaledEditor::fit (juce::Point<int> size) const
{
    const auto screen = getScreen();
    if (! screen.isEmpty())
    {
        // Leave room for the host's window frame
        size.x = juce::jmin (size.x, (screen.getWidth() - 20) * 100 / currentScale);
        size.y = juce::jmin (size.y, (screen.getHeight() - 80) * 100 / currentScale);
    }
    return { juce::jlimit (smallest.x, largest.x, size.x), juce::jlimit (smallest.y, largest.y, size.y) };
}

int ScaledEditor::getLargestScale() const
{
    const auto screen = getScreen();
    if (screen.isEmpty())
        return std::end (kScales)[-1];
    return stepFor (juce::jmin ((screen.getWidth() - 20) * 100 / smallest.x, (screen.getHeight() - 80) * 100 / smallest.y));
}

//==============================================================================
void ScaledEditor::applyScale()
{
    currentScale = juce::jmin (wantedScale, getLargestScale());
    content.setTransform (juce::AffineTransform::scale ((float) currentScale / 100.0f));

    const juce::ScopedValueSetter<bool> guard (resizing, true);
    setResizeLimits (toWindow (smallest.x), toWindow (smallest.y), toWindow (largest.x), toWindow (largest.y));
}

void ScaledEditor::applySize()
{
    // At 100 % a window larger than the screen stays possible, as it always was
    const auto size = currentScale > 100 ? fit (chosen) : chosen;
    const juce::ScopedValueSetter<bool> guard (resizing, true);
    setSize (toWindow (size.x), toWindow (size.y));
    resized();      // the scale may have changed and the window not
}

void ScaledEditor::setScale (int percent)
{
    wantedScale = stepFor (percent);
    const auto file = getSettingFile();
    file.getParentDirectory().createDirectory();
    file.replaceWithText (juce::String (wantedScale));

    applyScale();
    applySize();
}

void ScaledEditor::setContentLimits (int minWidth, int minHeight, int maxWidth, int maxHeight)
{
    smallest = { minWidth, minHeight };
    largest = { maxWidth, maxHeight };
    applyScale();
}

void ScaledEditor::setContentSize (int width, int height)
{
    chosen = { juce::jlimit (smallest.x, largest.x, width), juce::jlimit (smallest.y, largest.y, height) };
    applySize();
}

void ScaledEditor::addAllPlugins (TrackLink& link, ClashColours colours, juce::TextButton& button, juce::Component& header, juce::Component& helpOverlay)
{
    allPluginsLink = &link;
    allPluginsButton = &button;
    allPluginsHeader = &header;
    allPlugins = std::make_unique<AllPluginsPanel> (link, colours);
    allPlugins->onClose = [this] { showAllPlugins (false); };
    content.addChildComponent (*allPlugins);
    allPlugins->toBehind (&helpOverlay);
    button.setComponentID ("header.all");
    button.setColour (juce::TextButton::buttonOnColourId, colours.accent.withAlpha (0.3f));
    button.setColour (juce::TextButton::textColourOnId, colours.text);
    button.onClick = [this] { showAllPlugins (! allPlugins->isVisible()); };
    layoutAllPlugins();
    if (link.overview.open)
        showAllPlugins (true);
}

void ScaledEditor::showAllPlugins (bool show)
{
    if (show && content.getHeight() < kSmallestForAllPlugins)
        sizePicked (chosen.x, juce::jmax (kSmallestForAllPlugins + 120, smallest.y));     // leaves the mini view
    allPluginsLink->overview.open = show;
    layoutAllPlugins();
    allPlugins->setVisible (show);
    if (allPluginsButton != nullptr)
        allPluginsButton->setToggleState (show, juce::dontSendNotification);
}

void ScaledEditor::layoutAllPlugins()
{
    if (allPlugins == nullptr || allPluginsHeader == nullptr)
        return;
    if (allPlugins->isVisible() && content.getHeight() < kSmallestForAllPlugins)
        showAllPlugins (false);         // the mini view was chosen
    else
        allPlugins->setBounds (content.getLocalBounds().withTop (allPluginsHeader->getBottom()));
}

void ScaledEditor::fillScreen()
{
    if (getScreen().isEmpty())
        return;
    const auto size = fit ({ 0x3fff, 0x3fff });
    sizePicked (size.x, size.y);
}

//==============================================================================
void ScaledEditor::addViewItems (juce::PopupMenu& menu, std::initializer_list<NamedSize> sizes)
{
    const juce::Component::SafePointer<ScaledEditor> safe (this);

    menu.addSectionHeader ("Window");
    for (const auto& size : sizes)
        menu.addItem (size.name, [safe, size]
        {
            if (safe != nullptr)
                safe->sizePicked (size.width, size.height);
        });
    menu.addItem ("Fill the screen", [safe] { if (safe != nullptr) safe->fillScreen(); });

    menu.addSectionHeader ("Text and controls");
    const int most = getLargestScale();
    for (const int percent : kScales)
        menu.addItem (juce::String (percent) + " %", percent <= most, percent == currentScale,
                      [safe, percent] { if (safe != nullptr) safe->setScale (percent); });
}

} // namespace pfs
