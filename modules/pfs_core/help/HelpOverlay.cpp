/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

namespace pfs
{

HelpOverlay::HelpOverlay (Lookup lookupFn, Style styleToUse)
    : lookup (std::move (lookupFn)), style (std::move (styleToUse))
{
    setInterceptsMouseClicks (false, false);
}

void HelpOverlay::parentHierarchyChanged() { updateTimer(); }
void HelpOverlay::visibilityChanged()      { updateTimer(); }

void HelpOverlay::updateTimer()
{
    const bool shouldRun = getParentComponent() != nullptr && isVisible();

    if (shouldRun && ! isTimerRunning())
        startTimerHz (15);
    else if (! shouldRun && isTimerRunning())
    {
        stopTimer();
        lastHoveredID = {};
        currentHelpText = {};
        tooltipVisible = false;
        hoverStartTime = 0;
    }
}

void HelpOverlay::timerCallback()
{
    auto* parent = getParentComponent();
    if (parent == nullptr)
        return;

    auto mouseScreenPos = juce::Desktop::getMousePosition();
    auto localPos = getLocalPoint (nullptr, mouseScreenPos);

    if (! getLocalBounds().contains (localPos))
    {
        if (lastHoveredID.isNotEmpty() || tooltipVisible)
        {
            lastHoveredID = {};
            currentHelpText = {};
            tooltipVisible = false;
            hoverStartTime = 0;
            repaint();
        }
        return;
    }

    // Walk the parent's component tree (not ourselves)
    auto parentPos = parent->getLocalPoint (nullptr, mouseScreenPos);
    auto* hoveredComp = findDeepestComponentWithID (parent, parentPos);

    juce::String hoveredID;
    if (hoveredComp != nullptr)
        hoveredID = hoveredComp->getComponentID();

    if (hoveredID != lastHoveredID)
    {
        const bool wasShowing = tooltipVisible;
        lastHoveredID = hoveredID;
        tooltipVisible = false;
        currentHelpText = {};
        hoverStartTime = 0;

        if (hoveredID.isNotEmpty() && lookup != nullptr)
        {
            currentHelpText = lookup (hoveredID);
            if (currentHelpText.isNotEmpty() && hoveredComp != nullptr)
            {
                currentTargetBounds = getLocalArea (hoveredComp, hoveredComp->getLocalBounds());
                hoverStartTime = juce::Time::getMillisecondCounter();
            }
        }

        if (wasShowing)
            repaint();
        return;
    }

    if (! tooltipVisible && hoverStartTime > 0 && currentHelpText.isNotEmpty())
    {
        auto elapsed = juce::Time::getMillisecondCounter() - hoverStartTime;
        if (elapsed >= (juce::uint32) kHoverDelayMs)
        {
            tooltipVisible = true;
            repaint();
        }
    }
}

void HelpOverlay::paint (juce::Graphics& g)
{
    if (! style.dimBackground.isTransparent())
    {
        g.setColour (style.dimBackground);
        g.fillRect (getLocalBounds());
    }

    if (! tooltipVisible || currentHelpText.isEmpty())
        return;

    drawHelpTooltip (g, currentHelpText, currentTargetBounds);
}

void HelpOverlay::drawHelpTooltip (juce::Graphics& g, const juce::String& text,
                                   juce::Rectangle<int> targetBounds)
{
    const float maxWidth = 280.0f;
    const float padding = 8.0f;
    const float vertPadding = 5.0f;

    juce::AttributedString attrText;
    attrText.append (text, Fonts::getBody (12.0f), style.text);
    attrText.setJustification (juce::Justification::centredLeft);

    juce::TextLayout layout;
    layout.createLayout (attrText, maxWidth);

    float textWidth = juce::jmin (layout.getWidth() + padding * 2.0f, maxWidth + padding * 2.0f);
    float textHeight = layout.getHeight() + vertPadding * 2.0f;

    // Above the control, centred; below it if there is no room above.
    float x = (float) targetBounds.getCentreX() - textWidth / 2.0f;
    float y = (float) targetBounds.getY() - textHeight - 6.0f;
    if (y < 0.0f)
        y = (float) targetBounds.getBottom() + 6.0f;
    x = juce::jlimit (4.0f, (float) getWidth() - textWidth - 4.0f, x);

    auto box = juce::Rectangle<float> (x, y, textWidth, textHeight);

    juce::ColourGradient grad (style.fillTop, 0, box.getY(), style.fillBottom, 0, box.getBottom(), false);
    g.setGradientFill (grad);
    g.fillRoundedRectangle (box, 4.0f);

    g.setColour (style.bevelLight);
    g.drawLine (box.getX() + 4.0f, box.getY(), box.getRight() - 4.0f, box.getY(), 0.5f);
    g.drawLine (box.getX(), box.getY() + 4.0f, box.getX(), box.getBottom() - 4.0f, 0.5f);
    g.setColour (style.bevelDark);
    g.drawLine (box.getX() + 4.0f, box.getBottom(), box.getRight() - 4.0f, box.getBottom(), 0.5f);
    g.drawLine (box.getRight(), box.getY() + 4.0f, box.getRight(), box.getBottom() - 4.0f, 0.5f);

    g.setColour (style.outline);
    g.drawRoundedRectangle (box, 4.0f, 0.5f);

    layout.draw (g, box.reduced (padding, vertPadding));
}

juce::Component* HelpOverlay::findDeepestComponentWithID (juce::Component* root, juce::Point<int> pos)
{
    if (root == nullptr || root == this)
        return nullptr;

    for (int i = root->getNumChildComponents() - 1; i >= 0; --i)
    {
        auto* child = root->getChildComponent (i);
        if (child == this || ! child->isVisible())
            continue;
        if (style.skipIDs.contains (child->getComponentID()))
            continue;

        auto localPos = child->getLocalPoint (root, pos);
        if (child->getLocalBounds().contains (localPos))
        {
            auto* deeper = findDeepestComponentWithID (child, localPos);
            if (deeper != nullptr && deeper->getComponentID().isNotEmpty())
                return deeper;
            if (child->getComponentID().isNotEmpty())
                return child;
        }
    }

    return nullptr;
}

} // namespace pfs
