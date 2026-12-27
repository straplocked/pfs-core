/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "ClashView.h"

namespace pfs
{

using namespace link;

namespace
{
    juce::String formatHz (float hz)
    {
        return hz >= 1000.0f ? juce::String (hz / 1000.0f, 1) + " kHz"
                             : juce::String (juce::roundToInt (hz)) + " Hz";
    }

    juce::String formatDb (float db) { return juce::String (std::abs (db), 1) + " dB"; }

    const char* roleName (Role r)
    {
        switch (r)
        {
            case Role::lead:       return "Lead";
            case Role::support:    return "Support";
            case Role::background: return "Background";
            case Role::ignore:     return "Ignored";
            case Role::automatic:  break;
        }
        return "Auto";
    }
}

//==============================================================================
void ClashOverlay::paint (juce::Graphics& g, const ClashMonitor& monitor, const Axes& axes, const ClashColours& colours)
{
    ClashMonitor::Bands others;
    const auto* own = monitor.getOwnTrack();
    if (own == nullptr || ! monitor.getReferenceLevels (others))
        return;

    juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (axes.area.toNearestInt());

    std::array<float, kNumBands> xs;
    ClashMonitor::Bands ownLevels = own->displayDb;
    for (int b = 0; b < kNumBands; ++b)
    {
        const float hz = bandToHz ((float) b);
        const float tilt = axes.tiltDbPerOctave * std::log2 (hz / 1000.0f);
        xs[(size_t) b] = axes.x (hz);
        others[(size_t) b] += tilt;
        ownLevels[(size_t) b] += tilt;
    }

    // Red where the two overlap, as strong as the clash
    const auto& clash = monitor.getOwnClash();
    if (*std::max_element (clash.begin(), clash.end()) > 0.02f)
    {
        juce::Path overlap;
        overlap.startNewSubPath (xs.front(), axes.area.getBottom());
        for (size_t b = 0; b < xs.size(); ++b)
            overlap.lineTo (xs[b], axes.y (juce::jmin (others[b], ownLevels[b])));
        overlap.lineTo (xs.back(), axes.area.getBottom());
        overlap.closeSubPath();

        const auto gradient = [&] (float strongest)
        {
            juce::ColourGradient gr (colours.clash.withAlpha (strongest * clash.front()), xs.front(), 0.0f,
                                     colours.clash.withAlpha (strongest * clash.back()), xs.back(), 0.0f, false);
            for (size_t b = 1; b + 1 < xs.size(); ++b)
                gr.addColour ((double) ((xs[b] - xs.front()) / (xs.back() - xs.front())),
                              colours.clash.withAlpha (strongest * clash[b]));
            return gr;
        };
        g.setGradientFill (gradient (0.6f));
        g.fillPath (overlap);

        // A bar along the bottom says the same without relying on colour alone
        g.setGradientFill (gradient (1.0f));
        g.fillRect (juce::Rectangle<float> (xs.front(), axes.area.getBottom() - 4.0f, xs.back() - xs.front(), 4.0f));
    }

    juce::Path line;
    for (size_t b = 0; b < xs.size(); ++b)
    {
        const float y = axes.y (others[b]);
        if (b == 0)
            line.startNewSubPath (xs[b], y);
        else
            line.lineTo (xs[b], y);
    }
    const auto* reference = monitor.findTrack (monitor.getReference());
    const auto colour = reference != nullptr && ! reference->colour.isTransparent()
                            ? reference->colour.withMultipliedBrightness (1.2f) : colours.otherTrack;
    g.setColour (colour.withAlpha (0.75f));
    g.strokePath (line, juce::PathStrokeType (1.4f));

    // Who is in the way, for the worst few that have been going on for a while
    g.setFont (Fonts::getBold (11.0f));
    std::vector<juce::Rectangle<float>> used;
    for (auto& c : monitor.getClashes())
    {
        if (c.trackA != own->id && c.trackB != own->id)
            continue;
        const auto otherId = c.trackA == own->id ? c.trackB : c.trackA;
        const auto* other = monitor.findTrack (otherId);
        if (other == nullptr || (monitor.getReference() != 0 && monitor.getReference() != otherId))
            continue;

        const auto label = other->name.substring (0, 24);
        const float width = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), label) + 12.0f;
        auto box = juce::Rectangle<float> (width, 17.0f).withCentre ({ axes.x (c.hz), axes.area.getBottom() - 34.0f });
        box = box.constrainedWithin (axes.area.reduced (2.0f));
        if (std::any_of (used.begin(), used.end(), [&] (auto& u) { return u.expanded (3.0f).intersects (box); }))
            continue;

        g.setColour (colours.background.withAlpha (0.8f));
        g.fillRoundedRectangle (box, 4.0f);
        g.setColour (colours.clash);
        g.drawRoundedRectangle (box, 4.0f, 1.0f);
        g.setColour (colours.text);
        g.drawText (label, box, juce::Justification::centred, false);
        used.push_back (box);
        if (used.size() == 3)
            break;
    }
}

void ClashOverlay::paintSelection (juce::Graphics& g, const ClashMonitor::Clash& c, const Axes& axes, const ClashColours& colours)
{
    const float left = axes.x (c.lowHz), right = axes.x (c.highHz);
    const auto box = juce::Rectangle<float> (left, axes.area.getY(), right - left, axes.area.getHeight());
    g.setColour (colours.clash.withAlpha (0.08f));
    g.fillRect (box);
    g.setColour (colours.clash.withAlpha (0.6f));
    g.fillRect (box.withWidth (1.0f));
    g.fillRect (box.withLeft (right - 1.0f));
}

//==============================================================================
void ClashPanel::CheckBox::paintButton (juce::Graphics& g, bool isOver, bool)
{
    auto area = getLocalBounds().toFloat();
    const auto box = area.removeFromLeft (18.0f).withSizeKeepingCentre (14.0f, 14.0f);
    g.setColour (colours.raised.brighter (isOver ? 0.15f : 0.0f));
    g.fillRoundedRectangle (box, 3.0f);
    g.setColour (getToggleState() ? colours.accent : colours.textDim);
    g.drawRoundedRectangle (box, 3.0f, 1.0f);
    if (getToggleState())
        g.fillRoundedRectangle (box.reduced (3.5f), 1.5f);

    g.setColour (colours.text);
    g.setFont (Fonts::getBody (12.0f));
    g.drawText (getButtonText(), area.withTrimmedLeft (5.0f), juce::Justification::centredLeft, false);
}

//==============================================================================
class ClashPanel::ClashRow : public juce::Component
{
public:
    static constexpr int kHeight = 62;

    explicit ClashRow (ClashPanel& p) : panel (p)
    {
        for (auto* b : { &cutA, &cutB, &more })
        {
            b->setColour (juce::TextButton::textColourOffId, panel.colours.text);
            addAndMakeVisible (b);
        }
        cutA.onClick = [this] { panel.makeCut (clash, first); };
        cutB.onClick = [this] { panel.makeCut (clash, second); };
        more.setTooltip ("More ways to fix this clash");
        more.onClick = [this] { panel.showMore (clash, more); };
    }

    void set (const ClashMonitor::Clash& c)
    {
        clash = c;
        // The suggested one comes first and in colour
        first = c.giveWay;
        second = c.giveWay == c.trackA ? c.trackB : c.trackA;
        setUp (cutA, first, true);
        setUp (cutB, second, false);

        const auto* a = panel.monitor.findTrack (c.trackA);
        const auto* b = panel.monitor.findTrack (c.trackB);
        nameA = a != nullptr ? a->name : juce::String();
        nameB = b != nullptr ? b->name : juce::String();
        if (b != nullptr && b->isSelf)
            std::swap (nameA, nameB);
        const auto* own = panel.monitor.getOwnTrack();
        involvesOwn = own != nullptr && (own->id == c.trackA || own->id == c.trackB);
        more.setVisible (involvesOwn && panel.onDuck != nullptr);
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds().toFloat().reduced (0.0f, 2.0f);
        const auto* s = panel.getSelected();
        const bool isSelected = s != nullptr && s->trackA == clash.trackA && s->trackB == clash.trackB
                                && std::abs (std::log2 (s->hz / clash.hz)) < 0.2f;
        g.setColour (panel.colours.raised.brighter (isSelected ? 0.15f : 0.0f));
        g.fillRoundedRectangle (area, 4.0f);

        // How bad it is
        auto meter = area.removeFromLeft (4.0f);
        g.setColour (panel.colours.clash.withAlpha (0.25f));
        g.fillRoundedRectangle (meter, 2.0f);
        g.setColour (panel.colours.clash);
        g.fillRoundedRectangle (meter.removeFromBottom (meter.getHeight() * juce::jlimit (0.1f, 1.0f, clash.score)), 2.0f);

        auto line = area.reduced (8.0f, 5.0f).removeFromTop (18.0f);
        g.setFont (Fonts::getMono (11.5f));
        g.setColour (panel.colours.clash.brighter (0.4f));
        g.drawText (formatHz (clash.hz), line.removeFromRight (62.0f), juce::Justification::centredRight, false);
        g.setFont (Fonts::getBold (12.0f));
        g.setColour (involvesOwn ? panel.colours.text : panel.colours.text.withAlpha (0.8f));
        g.drawText (nameA + "  /  " + nameB, line, juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto buttons = getLocalBounds().reduced (12, 7).removeFromBottom (22);
        if (more.isVisible())
        {
            more.setBounds (buttons.removeFromRight (24));
            buttons.removeFromRight (4);
        }
        cutA.setBounds (buttons.removeFromLeft (buttons.getWidth() / 2 - 2));
        buttons.removeFromLeft (4);
        cutB.setBounds (buttons);
    }

    void mouseDown (const juce::MouseEvent&) override
    {
        const auto* own = panel.monitor.getOwnTrack();
        const auto other = own != nullptr && clash.trackA == own->id ? clash.trackB : clash.trackA;
        panel.hasSelected = involvesOwn && ! (panel.hasSelected && juce::exactlyEqual (panel.selected.hz, clash.hz));
        panel.selected = clash;
        if (panel.hasSelected)
        {
            panel.link.setShownOnGraph (true);
            if (panel.monitor.getReference() != 0)
                panel.monitor.setReference (other);
        }
        panel.refresh();
    }

private:
    void setUp (juce::TextButton& b, ClashMonitor::TrackId id, bool suggested)
    {
        const auto* t = panel.monitor.findTrack (id);
        const bool possible = t != nullptr && (t->isSelf ? panel.onOwnCut != nullptr : t->acceptsCuts);
        b.setEnabled (possible);
        b.setButtonText (t == nullptr ? juce::String() : "Cut " + (t->isSelf ? juce::String ("this track") : t->name));
        b.setTooltip (t == nullptr ? juce::String()
                      : possible   ? "Adds an EQ band on " + t->name + ": " + formatDb (clash.cut.gainDb) + " down at " + formatHz (clash.cut.hz)
                                   : "Put an Advanced EQ on " + t->name + " to cut there");
        b.setColour (juce::TextButton::buttonOnColourId, panel.colours.accent.withAlpha (0.3f));
        b.setColour (juce::TextButton::textColourOnId, panel.colours.text);
        b.setToggleState (suggested && possible, juce::dontSendNotification);
    }

    ClashPanel& panel;
    ClashMonitor::Clash clash;
    ClashMonitor::TrackId first = 0, second = 0;
    juce::String nameA, nameB;
    bool involvesOwn = false;
    juce::TextButton cutA, cutB, more { "..." };
};

//==============================================================================
class ClashPanel::TrackRow : public juce::Component
{
public:
    static constexpr int kHeight = 40;

    explicit TrackRow (ClashPanel& p) : panel (p)
    {
        for (auto r : { Role::automatic, Role::lead, Role::support, Role::background, Role::ignore })
            role.addItem (roleName (r), (int) r + 1);
        role.setTooltip ("Priority: when two tracks clash, the lower one is asked to give way. "
                         "Ignored tracks are left out, which is right for buses.");
        role.onChange = [this]
        {
            panel.monitor.sendRole (track.id, (Role) (role.getSelectedId() - 1));
            changedAtMs = nowMs();
        };
        addAndMakeVisible (role);
    }

    void set (const ClashMonitor::Track& t)
    {
        track = t;
        // The answer takes a moment to come back: don't flick to the old value
        if (nowMs() - changedAtMs > 500 && ! role.isPopupActive())
            role.setSelectedId ((int) t.role + 1, juce::dontSendNotification);

        juce::String automatic = "Auto";
        if (t.role == Role::automatic)
            automatic << " (" << juce::String (t.ignored ? "bus" : roleName (ClashMonitor::effectiveRole (t))).toLowerCase() << ")";
        if (role.getItemText (0) != automatic)
        {
            role.changeItemText (1, automatic);
            if (role.getSelectedId() == 1)
                role.setText (automatic, juce::dontSendNotification);
        }
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced (0.0f, 2.0f);
        g.setColour (panel.colours.raised);
        g.fillRoundedRectangle (area, 4.0f);
        if (track.id == panel.monitor.getReference())
        {
            g.setColour (panel.colours.otherTrack);
            g.drawRoundedRectangle (area.reduced (0.5f), 4.0f, 1.0f);
        }

        const auto colour = track.isSelf ? panel.colours.accent
                            : track.colour.isTransparent() ? panel.colours.otherTrack : track.colour;
        g.setColour (colour);
        g.fillRoundedRectangle (area.withWidth (4.0f), 2.0f);

        auto spectrum = getLocalBounds().reduced (0, 5).withLeft (getWidth() - 164).withWidth (52).toFloat();
        juce::Path p;
        p.startNewSubPath (spectrum.getBottomLeft());
        for (int b = 0; b < kNumBands; b += 2)
            p.lineTo (spectrum.getX() + spectrum.getWidth() * (float) b / (float) (kNumBands - 1),
                      juce::jmap (juce::jlimit (-90.0f, 0.0f, track.displayDb[(size_t) b]), -90.0f, 0.0f,
                                  spectrum.getBottom(), spectrum.getY()));
        p.lineTo (spectrum.getBottomRight());
        p.closeSubPath();
        g.setColour (colour.withAlpha (track.ignored ? 0.2f : 0.55f));
        g.fillPath (p);

        g.setColour (track.ignored ? panel.colours.textDim : panel.colours.text);
        g.setFont (track.isSelf ? Fonts::getBold (12.0f) : Fonts::getBody (12.0f));
        g.drawText (track.name,
                    getLocalBounds().withLeft (12).withRight (getWidth() - 168), juce::Justification::centredLeft, true);
    }

    void resized() override { role.setBounds (getLocalBounds().removeFromRight (108).reduced (4, 8)); }

    void mouseDown (const juce::MouseEvent&) override
    {
        if (track.isSelf)
            return;
        panel.monitor.setReference (panel.monitor.getReference() == track.id ? 0 : track.id);
        panel.link.setShownOnGraph (true);
        panel.refresh();
    }

    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        if (track.isSelf)
            panel.editOwnName();
    }

private:
    ClashPanel& panel;
    ClashMonitor::Track track;
    juce::ComboBox role;
    int64_t changedAtMs = 0;
};

//==============================================================================
class ClashPanel::Content : public juce::Component
{
public:
    explicit Content (ClashPanel& p) : panel (p) {}

    void refresh (bool reorder)
    {
        const auto& tracks = panel.monitor.getTracks();

        // The list holds still under the mouse, so that a click can't land on
        // a row that has just moved there.
        if (reorder || ! isMouseOver (true))
            pickClashes();
        std::erase_if (clashes, [this] (auto& c)
        {
            return panel.monitor.findTrack (c.trackA) == nullptr || panel.monitor.findTrack (c.trackB) == nullptr;
        });

        setCount (clashRows, (int) clashes.size());
        setCount (trackRows, (int) tracks.size());
        for (int i = 0; i < clashRows.size(); ++i)
            clashRows[i]->set (clashes[(size_t) i]);
        for (int i = 0; i < trackRows.size(); ++i)
            trackRows[i]->set (tracks[(size_t) i]);

        const int needed = 2 * kHeading + juce::jmax (kEmpty, clashRows.size() * ClashRow::kHeight)
                           + trackRows.size() * TrackRow::kHeight + (tracks.size() < 2 ? kEmpty : 0);
        if (needed != getHeight())
            setSize (getWidth(), needed);
        layOut();
        repaint();
    }

    void resized() override { layOut(); }

    void paint (juce::Graphics& g) override
    {
        g.setFont (Fonts::getBold (12.0f));
        g.setColour (panel.colours.textDim);
        g.drawText ("CLASHES", 2, 0, getWidth(), kHeading, juce::Justification::centredLeft, false);
        g.drawText ("TRACKS", 2, tracksTop - kHeading, getWidth(), kHeading, juce::Justification::centredLeft, false);

        g.setFont (Fonts::getBody (12.0f));
        if (clashRows.isEmpty())
            g.drawFittedText ("None so far. Play the song: clashes that keep coming back show up here after a few seconds.",
                              juce::Rectangle<int> (2, kHeading, getWidth() - 4, kEmpty), juce::Justification::topLeft, 3);
        if (trackRows.size() < 2)
            g.drawFittedText ("No other tracks yet. Put any Advanced plugin on each track you want to compare.",
                              juce::Rectangle<int> (2, getHeight() - kEmpty + 6, getWidth() - 4, kEmpty - 6),
                              juce::Justification::topLeft, 3);
    }

private:
    static constexpr int kHeading = 24, kEmpty = 56, kMaxRows = 5;

    void pickClashes()
    {
        clashes = panel.monitor.getClashes();
        const auto* own = panel.monitor.getOwnTrack();
        const auto ownId = own != nullptr ? own->id : 0;
        // This track's clashes first, then the worst. In coarse steps, or
        // near-equal rows would keep swapping places.
        const auto rank = [ownId] (const ClashMonitor::Clash& c)
        {
            const bool involvesOwn = c.trackA == ownId || c.trackB == ownId;
            return std::make_tuple (! involvesOwn, -juce::roundToInt (c.score * 5.0f), c.trackA, c.trackB, c.hz);
        };
        std::sort (clashes.begin(), clashes.end(), [&] (auto& x, auto& y) { return rank (x) < rank (y); });
        if (clashes.size() > kMaxRows)
            clashes.resize (kMaxRows);
    }

    template <typename Row>
    void setCount (juce::OwnedArray<Row>& rows, int count)
    {
        while (rows.size() > count)
            rows.removeLast();
        while (rows.size() < count)
            addAndMakeVisible (rows.add (new Row (panel)));
    }

    void layOut()
    {
        int y = kHeading;
        for (auto* r : clashRows)
        {
            r->setBounds (0, y, getWidth(), ClashRow::kHeight);
            r->resized();   // its "more" button comes and goes
            y += ClashRow::kHeight;
        }
        if (clashRows.isEmpty())
            y += kEmpty;
        y += kHeading;
        tracksTop = y;
        for (auto* r : trackRows)
        {
            r->setBounds (0, y, getWidth(), TrackRow::kHeight);
            y += TrackRow::kHeight;
        }
    }

    ClashPanel& panel;
    std::vector<ClashMonitor::Clash> clashes;
    juce::OwnedArray<ClashRow> clashRows;
    juce::OwnedArray<TrackRow> trackRows;
    int tracksTop = 0;
};

//==============================================================================
ClashPanel::ClashPanel (TrackLink& l, ClashMonitor& m, ClashColours c)
    : link (l), monitor (m), colours (c), content (std::make_unique<Content> (*this))
{
    closeButton.setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    closeButton.setColour (juce::TextButton::textColourOffId, colours.textDim);
    closeButton.onClick = [this]
    {
        if (onClose)
            onClose();
    };
    addAndMakeVisible (closeButton);

    graphToggle.setButtonText ("Show on graph");
    graphToggle.setTooltip ("Draws the other tracks behind this one and marks clashes in red");
    graphToggle.onClick = [this]
    {
        link.setShownOnGraph (graphToggle.getToggleState());
        if (onStateChanged)
            onStateChanged();
    };
    addAndMakeVisible (graphToggle);

    referenceBox.setTooltip ("Compare this track with all others, or with one");
    referenceBox.onChange = [this] { monitor.setReference ((ClashMonitor::TrackId) (referenceBox.getSelectedId() - 1)); };
    addAndMakeVisible (referenceBox);

    viewport.setViewedComponent (content.get(), false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollBarThickness (8);
    viewport.getVerticalScrollBar().setColour (juce::ScrollBar::thumbColourId, colours.textDim.withAlpha (0.5f));
    addAndMakeVisible (viewport);
}

ClashPanel::~ClashPanel() { stopTimer(); }

void ClashPanel::visibilityChanged()
{
    if (isVisible())
    {
        refresh();
        startTimerHz (8);
    }
    else
    {
        stopTimer();
        hasSelected = false;
    }
}

void ClashPanel::timerCallback() { refresh(); }

void ClashPanel::refresh (bool reorder)
{
    graphToggle.setToggleState (link.isShownOnGraph(), juce::dontSendNotification);

    // Rebuild the menu only when the tracks change, never while it is open
    juce::String items;
    for (auto& t : monitor.getTracks())
        if (! t.isSelf)
            items << (int) t.id << ":" << t.name << "\n";
    if ((items != referenceItems || referenceBox.getNumItems() == 0) && ! referenceBox.isPopupActive())
    {
        referenceItems = items;
        referenceBox.clear (juce::dontSendNotification);
        referenceBox.addItem ("Against all tracks", 1);
        for (auto& t : monitor.getTracks())
            if (! t.isSelf)
                referenceBox.addItem ("Against " + t.name, (int) t.id + 1);
    }
    if (! referenceBox.isPopupActive())
        referenceBox.setSelectedId ((int) monitor.getReference() + 1, juce::dontSendNotification);

    if (hasSelected && (monitor.findTrack (selected.trackA) == nullptr || monitor.findTrack (selected.trackB) == nullptr))
        hasSelected = false;

    if (notice.isNotEmpty() && nowMs() > noticeUntilMs)
    {
        notice.clear();
        repaint();
    }
    content->refresh (reorder);
}

void ClashPanel::makeCut (const ClashMonitor::Clash& c, ClashMonitor::TrackId on)
{
    const auto clash = c;   // the list changes below
    const auto* t = monitor.findTrack (on);
    if (t == nullptr)
        return;

    bool done = false;
    if (t->isSelf)
    {
        done = onOwnCut != nullptr && onOwnCut (clash.cut);
    }
    else
    {
        done = monitor.sendCut (on, clash.cut);
    }

    notice = done ? "Cut " + t->name + " by " + formatDb (clash.cut.gainDb) + " at " + formatHz (clash.cut.hz)
                  : t->isSelf ? juce::String ("No free band at ") + formatHz (clash.cut.hz)
                              : t->name + " did not answer. Try again.";
    noticeUntilMs = nowMs() + 6000;
    if (done)
    {
        hasSelected = false;
        monitor.forgetPair (clash.trackA, clash.trackB);   // listen afresh
    }
    repaint();
    // Not now: this call came from a button in the list
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<ClashPanel> (this)]
    {
        if (safe != nullptr)
            safe->refresh (true);
    });
}

void ClashPanel::showMore (const ClashMonitor::Clash& c, juce::Component& button)
{
    const auto* own = monitor.getOwnTrack();
    if (own == nullptr || onDuck == nullptr)
        return;
    const auto* other = monitor.findTrack (own->id == c.trackA ? c.trackB : c.trackA);
    if (other == nullptr)
        return;

    // How loud the other track is in this range, to set the threshold
    float energy = 0.0f;
    for (int b = 0; b < kNumBands; ++b)
        if (const float hz = bandToHz ((float) b); hz >= c.lowHz && hz <= c.highHz)
            energy += std::pow (10.0f, other->levelsDb[(size_t) b] / 10.0f);
    const float level = energy > 1.0e-12f ? 10.0f * std::log10 (energy) : kFloorDb;

    juce::PopupMenu menu;
    menu.setLookAndFeel (&getLookAndFeel());
    menu.addSectionHeader ("Cut this track only while " + other->name + " plays");
    menu.addItem ("Add a ducking band at " + formatHz (c.cut.hz),
                  [safe = juce::Component::SafePointer<ClashPanel> (this), cut = c.cut, level, name = other->name]
    {
        if (safe == nullptr || safe->onDuck == nullptr)
            return;
        safe->notice = safe->onDuck (cut, level) ? "Now choose " + name + " as this plugin's sidechain in your DAW"
                                                 : "No free band at " + formatHz (cut.hz);
        safe->noticeUntilMs = nowMs() + 15000;
        safe->repaint();
    });
    menu.addItem ("Needs " + other->name + " as this plugin's sidechain", false, false, nullptr);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (button));
}

void ClashPanel::editOwnName()
{
    nameEditor = std::make_unique<juce::TextEditor>();
    nameEditor->setText (link.getTrackName(), false);
    nameEditor->setTextToShowWhenEmpty ("Name from the DAW", colours.textDim);
    nameEditor->setFont (Fonts::getBody (13.0f));
    nameEditor->setBounds (getLocalBounds().removeFromBottom (30).reduced (6, 2));
    addAndMakeVisible (*nameEditor);
    nameEditor->selectAll();
    nameEditor->grabKeyboardFocus();

    const auto close = [safe = juce::Component::SafePointer<ClashPanel> (this)] (bool keep)
    {
        juce::MessageManager::callAsync ([safe, keep]
        {
            if (safe == nullptr || safe->nameEditor == nullptr)
                return;
            if (keep)
            {
                safe->link.setCustomName (safe->nameEditor->getText());
                if (safe->onStateChanged)
                    safe->onStateChanged();
            }
            safe->nameEditor.reset();
        });
    };
    nameEditor->onReturnKey = [close] { close (true); };
    nameEditor->onFocusLost = [close] { close (true); };
    nameEditor->onEscapeKey = [close] { close (false); };
}

void ClashPanel::paint (juce::Graphics& g)
{
    g.fillAll (colours.background);
    g.setColour (colours.outline);
    g.fillRect (0, 0, 1, getHeight());

    g.setColour (colours.text);
    g.setFont (Fonts::getBold (14.0f));
    g.drawText ("Track clashes", 12, 6, getWidth() - 48, 22, juce::Justification::centredLeft, false);

    if (notice.isNotEmpty())
    {
        g.setColour (colours.accent);
        g.setFont (Fonts::getBody (11.5f));
        g.drawFittedText (notice, getLocalBounds().removeFromBottom (30).reduced (12, 0), juce::Justification::centredLeft, 2);
    }
}

void ClashPanel::resized()
{
    auto area = getLocalBounds().reduced (10, 6);
    closeButton.setBounds (area.removeFromTop (22).removeFromRight (22));
    area.removeFromTop (6);
    auto row = area.removeFromTop (24);
    graphToggle.setBounds (row.removeFromLeft (120));
    referenceBox.setBounds (row);
    area.removeFromTop (6);
    area.removeFromBottom (26);   // notices
    viewport.setBounds (area);
    content->setSize (area.getWidth() - 10, juce::jmax (10, content->getHeight()));
}

} // namespace pfs
