/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "AllPluginsPanel.h"

namespace pfs
{

using namespace link;

namespace
{
    constexpr int kHeaderHeight = 36, kGap = 6, kTrackWidth = 118, kTitleHeight = 22, kControlHeight = 32;

    struct KindInfo { PluginKind kind; const char* name; uint32_t colour; };
    constexpr KindInfo kKinds[] = {
        { PluginKind::eq,         "EQ",         0xff5ec8ff }, { PluginKind::compressor, "Compressor", 0xffffb347 },
        { PluginKind::multiband,  "Multiband",  0xffb58cff }, { PluginKind::gate,       "Gate",       0xff6fe3a1 },
        { PluginKind::deesser,    "De-Esser",   0xffff8fc7 }, { PluginKind::saturator,  "Saturator",  0xffff7a4d },
        { PluginKind::delay,      "Delay",      0xff4fd6d2 }, { PluginKind::reverb,     "Reverb",     0xff8fa8ff },
        { PluginKind::limiter,    "Limiter",    0xffffe066 } };

    float xOf (float hz, juce::Rectangle<float> area)
    {
        return area.getX() + hzToBand (juce::jmax (kMinHz, hz)) / (float) (kNumBands - 1) * area.getWidth();
    }
    float hzAt (float x, juce::Rectangle<float> area)
    {
        return bandToHz (juce::jlimit (0.0f, 1.0f, (x - area.getX()) / area.getWidth()) * (float) (kNumBands - 1));
    }
    float yOf (float db, float range, juce::Rectangle<float> area)
    {
        return area.getCentreY() - juce::jlimit (-1.1f, 1.1f, db / range) * 0.5f * area.getHeight();
    }
}

const std::array<AllPluginsPanel::CardSize, AllPluginsPanel::kNumSizes> AllPluginsPanel::kSizes
    { { { 150, 44, 2, 1 }, { 214, 84, 3, 1 }, { 300, 130, 4, 2 }, { 420, 190, 4, 3 } } };

int AllPluginsPanel::heightOf (const CardSize& s)
{
    return kTitleHeight + s.graphHeight + s.controlRows * kControlHeight + 4;
}

juce::String AllPluginsPanel::nameOf (PluginKind kind)
{
    for (const auto& k : kKinds)
        if (k.kind == kind)
            return k.name;
    return "Plugin";    // newer than this one
}

juce::Colour AllPluginsPanel::colourOf (PluginKind kind)
{
    for (const auto& k : kKinds)
        if (k.kind == kind)
            return juce::Colour (k.colour);
    return juce::Colours::grey;
}

//==============================================================================
/** One plugin. Shows what it publishes, and its own idea of it for a moment
 *  after the user moved something, because the answer takes a while. */
class AllPluginsPanel::Card : public juce::Component
{
public:
    Card (AllPluginsPanel& p, uint64_t instance, PluginKind k) : owner (p), id (instance), kind (k)
    {
        levels.fill (kFloorDb);
        reduction.fill (0.0f);
    }

    ~Card() override
    {
        if (movingControl >= 0 || movingHandle >= 0)
            owner.finish (*this);
    }

    void update (const InstanceState& published, const ClashMonitor::Bands* spectrum, bool own, bool isSelected)
    {
        if (movingControl < 0 && movingHandle < 0 && juce::Time::getMillisecondCounter() > ownUntil)
            state = published;
        else
        {
            state.reductionDb = published.reductionDb;
            state.curveDb = published.curveDb;
            // The words for the new value come from the plugin
            for (size_t i = 0; i < state.controls.size(); ++i)
                if (state.controls[i].parameter == published.controls[i].parameter)
                    state.controls[i].text = published.controls[i].text;
        }
        isOwn = own;
        selected = isSelected;
        if (spectrum != nullptr)
            for (size_t b = 0; b < levels.size(); ++b)
                levels[b] += ((*spectrum)[b] > levels[b] ? 0.7f : 0.2f) * ((*spectrum)[b] - levels[b]);
        reduction[newest = (newest + 1) % reduction.size()] = state.reductionDb;
        repaint();
    }

    void setLayout (const CardSize& s) { layout = s; resized(); repaint(); }

    void flash (const juce::String& text)
    {
        flashText = text;
        flashUntil = juce::Time::getMillisecondCounter() + 1500;
        repaint();
    }

    //==========================================================================
    int getNumControls() const { return juce::jmin ((int) state.numControls, layout.columns * layout.controlRows); }

    juce::Rectangle<float> controlBounds (int index) const
    {
        const float width = ((float) getWidth() - 6.0f) / (float) layout.columns;
        return { 3.0f + width * (float) (index % layout.columns), controlsTop + (float) (index / layout.columns * kControlHeight), width, (float) kControlHeight };
    }

    juce::Point<float> handlePosition (int index) const
    {
        const auto& h = state.handles[(size_t) index];
        return { xOf (h.hz, graph), yOf (h.db, state.curveRangeDb, graph) };
    }

    void resized() override
    {
        controlsTop = (float) (getHeight() - layout.controlRows * kControlHeight - 2);
        graph = juce::Rectangle<float> (1.0f, (float) kTitleHeight, (float) getWidth() - 2.0f, controlsTop - (float) kTitleHeight - 2.0f);
        auto top = getLocalBounds().removeFromTop (kTitleHeight).reduced (3, 3);
        bypassArea = top.removeFromRight (30);
        top.removeFromRight (2);
        menuArea = top.removeFromRight (18);
        titleArea = top.withTrimmedLeft (4);
    }

    //==========================================================================
    void paint (juce::Graphics& g) override
    {
        const auto& c = owner.colours;
        const auto accent = colourOf (kind);
        const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (c.raised);
        g.fillRoundedRectangle (bounds, 4.0f);

        {
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (graph.toNearestInt());
            paintGraph (g, accent);
        }

        g.setColour (accent);
        g.fillRoundedRectangle (juce::Rectangle<float> (3.0f, 5.0f, 3.0f, 12.0f), 1.5f);
        g.setFont (Fonts::getBold (12.0f));
        g.setColour (state.bypassed != 0 ? c.textDim : c.text);
        auto line = titleArea.withTrimmedLeft (4);
        const auto name = nameOf (kind) + (isOwn ? " (this one)" : "");
        const int nameWidth = juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), name)));
        g.drawText (name, line.removeFromLeft (juce::jmin (nameWidth, line.getWidth())), juce::Justification::centredLeft, true);
        if (line.getWidth() > 40)
        {
            g.setFont (Fonts::getBody (11.0f));
            g.setColour (c.textDim);
            const auto preset = juce::Time::getMillisecondCounter() < flashUntil ? flashText
                              : fromChars (state.presetName) + (state.presetModified != 0 ? "*" : "");
            g.drawText (preset, line.withTrimmedLeft (8), juce::Justification::centredLeft, true);
        }

        g.setFont (Fonts::getBody (11.0f));
        g.setColour (c.textDim);
        juce::Path arrow;
        const auto m = menuArea.toFloat().getCentre();
        arrow.addTriangle (m.x - 4.0f, m.y - 2.0f, m.x + 4.0f, m.y - 2.0f, m.x, m.y + 3.0f);
        g.fillPath (arrow);
        if (state.bypassed != 0)
        {
            g.setColour (c.clash.withAlpha (0.4f));
            g.fillRoundedRectangle (bypassArea.toFloat(), 3.0f);
        }
        g.setColour (state.bypassed != 0 ? c.text : c.textDim);
        g.drawText ("Byp", bypassArea, juce::Justification::centred, false);

        for (int i = 0; i < getNumControls(); ++i)
            paintControl (g, i, accent);

        g.setColour (selected ? c.accent : isOwn ? c.accent.withAlpha (0.45f) : c.outline);
        g.drawRoundedRectangle (bounds.reduced (selected ? 0.5f : 0.0f), 4.0f, selected ? 2.0f : 1.0f);
    }

    //==========================================================================
    void mouseMove (const juce::MouseEvent& e) override
    {
        hoveredHandle = findHandle (e.position);
        hoveredControl = findControl (e.position);
        // Help over the name only: elsewhere it would hide what one works on
        setComponentID (titleArea.contains (e.getPosition()) ? "all.card" : "");
        repaint();
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        hoveredHandle = hoveredControl = -1;
        repaint();
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const int handle = findHandle (e.position);
        if (e.mods.isPopupMenu())
        {
            if (handle >= 0)
                showHandleMenu (handle);
            else
                owner.showCardMenu (*this, nullptr);
            return;
        }
        if (menuArea.contains (e.getPosition()))
        {
            owner.showCardMenu (*this, this);
            return;
        }
        if (bypassArea.contains (e.getPosition()))
        {
            toggleBypass();
            return;
        }
        if (titleArea.contains (e.getPosition()))
        {
            if (e.getNumberOfClicks() == 1)
                owner.select (id, e.mods.isCommandDown() || e.mods.isShiftDown());
            return;
        }
        if (e.getNumberOfClicks() > 1)
            return;     // mouseDoubleClick() does it

        if (handle >= 0)
        {
            const auto& h = state.handles[(size_t) handle];
            if (e.mods.isAltDown() && h.bypass != 0)
            {
                setHandleValue (h.bypass, h.bypassed != 0 ? 0.0f : 1.0f);
                finish();
                return;
            }
            movingHandle = handle;
            startHandle = h;
            return;
        }
        if (const int control = findControl (e.position); control >= 0)
        {
            const auto& c = state.controls[(size_t) control];
            if (c.kind == ControlState::toggle)
            {
                change (control, c.normalised >= 0.5f ? 0.0f : 1.0f);
                finish();
                return;
            }
            movingControl = control;
            startValue = c.normalised;
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto offset = e.position - e.mouseDownPosition;
        const float fine = e.mods.isShiftDown() ? 0.2f : 1.0f;
        if (movingControl >= 0)
        {
            change (movingControl, juce::jlimit (0.0f, 1.0f, startValue + (offset.x - offset.y) * fine / 180.0f));
        }
        else if (movingHandle >= 0)
        {
            auto& h = state.handles[(size_t) movingHandle];
            if (h.frequency != 0)
            {
                h.hz = hzAt (xOf (startHandle.hz, graph) + offset.x * fine, graph);
                setHandleValue (h.frequency, h.hz);
            }
            if (h.gain != 0)
            {
                h.db = juce::jlimit (-state.curveRangeDb, state.curveRangeDb, startHandle.db - offset.y * fine * 2.0f * state.curveRangeDb / graph.getHeight());
                setHandleValue (h.gain, h.db / juce::jmax (0.05f, h.dbPerGain));
            }
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (movingControl < 0 && movingHandle < 0)
            return;
        const int control = std::exchange (movingControl, -1);
        movingHandle = -1;
        // A click on a list goes to its next entry
        if (control >= 0 && ! e.mouseWasDraggedSinceMouseDown())
            if (const auto& c = state.controls[(size_t) control]; c.kind == ControlState::choice && c.steps > 1)
            {
                const int step = juce::roundToInt (c.normalised * (float) (c.steps - 1)) + 1;
                change (control, step >= (int) c.steps ? 0.0f : (float) step / (float) (c.steps - 1));
            }
        finish();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu() || menuArea.contains (e.getPosition()) || bypassArea.contains (e.getPosition()))
            return;
        if (titleArea.contains (e.getPosition()))
        {
            owner.maximise (id);
            return;
        }
        if (const int handle = findHandle (e.position); handle >= 0)
        {
            if (const auto& h = state.handles[(size_t) handle]; h.gain != 0)
                setHandleValue (h.gain, 0.0f);
            finish();
        }
        else if (const int control = findControl (e.position); control >= 0)
        {
            const auto& c = state.controls[(size_t) control];
            if (c.kind == ControlState::knob)
                change (control, c.defaultNormalised);
            finish();
        }
        else if (state.canAddHandle != 0 && graph.contains (e.position))
        {
            const float db = (graph.getCentreY() - e.position.y) / (0.5f * graph.getHeight()) * state.curveRangeDb;
            owner.session.send (id, { SettingsCommand::addHandle, 0, hzAt (e.position.x, graph), db });
        }
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        const float delta = (wheel.isReversed ? -wheel.deltaY : wheel.deltaY) * (e.mods.isShiftDown() ? 0.2f : 1.0f);
        if (const int handle = findHandle (e.position); handle >= 0 && state.handles[(size_t) handle].quality != 0)
        {
            auto& h = state.handles[(size_t) handle];
            h.q *= std::pow (2.0f, delta * 1.5f);
            setHandleValue (h.quality, h.q);     // one undo step per scroll: the plugin ends it after a pause
            return;
        }
        // Anywhere else the wheel scrolls the list: too easy to change a control by accident
        juce::Component::mouseWheelMove (e, wheel);
    }

    AllPluginsPanel& owner;
    const uint64_t id;
    const PluginKind kind;
    InstanceState state;
    bool selected = false;

    /** Until the plugin has carried out an edit, what it publishes is old. */
    void hold() { ownUntil = juce::Time::getMillisecondCounter() + 150; }

    void toggleBypass()
    {
        if (state.bypassParameter == 0)
            return;
        const bool bypass = state.bypassed == 0;
        for (auto* card : owner.peersOf (*this))
        {
            owner.session.setValue (card->id, card->state.bypassParameter, bypass ? 1.0f : 0.0f);
            owner.session.endGesture (card->id);
            card->state.bypassed = bypass ? 1u : 0u;
            card->hold();
        }
        repaint();
    }

private:
    void change (int control, float normalised) { owner.changeControl (*this, control, normalised); }
    void finish()                               { owner.finish (*this); }

    void setHandleValue (uint32_t parameter, float value)
    {
        owner.session.setValue (id, parameter, value);
        hold();
        repaint();
    }

    int findControl (juce::Point<float> position) const
    {
        for (int i = 0; i < getNumControls(); ++i)
            if (controlBounds (i).contains (position))
                return i;
        return -1;
    }

    int findHandle (juce::Point<float> position) const
    {
        int best = -1;
        float distance = 10.0f;
        if (graph.contains (position))
            for (int i = 0; i < (int) state.numHandles; ++i)
                if (const float d = handlePosition (i).getDistanceFrom (position); d < distance)
                {
                    distance = d;
                    best = i;
                }
        return best;
    }

    void showHandleMenu (int index)
    {
        const auto h = state.handles[(size_t) index];
        juce::PopupMenu menu;
        menu.setLookAndFeel (&getLookAndFeel());
        const auto item = [&] (const juce::String& text, bool ticked, uint32_t parameter, float value)
        {
            if (parameter != 0)
                menu.addItem (text, true, ticked, [this, parameter, value] { setHandleValue (parameter, value); finish(); });
        };
        item ("Bypass", h.bypassed != 0, h.bypass, h.bypassed != 0 ? 0.0f : 1.0f);
        item ("Gain to 0 dB", false, h.gain, 0.0f);
        item ("Delete", false, h.active, 0.0f);
        menu.showMenuAsync (juce::PopupMenu::Options().withDeletionCheck (*this));
    }

    void paintGraph (juce::Graphics& g, juce::Colour accent)
    {
        const auto& c = owner.colours;
        const float strength = state.bypassed != 0 ? 0.35f : 1.0f;
        g.setColour (c.background);
        g.fillRect (graph);
        g.setColour (c.outline.withAlpha (0.6f));
        for (float hz : { 100.0f, 1000.0f, 10000.0f })
            g.fillRect (xOf (hz, graph), graph.getY(), 1.0f, graph.getHeight());

        // What comes out, -90 to 0 dB
        juce::Path spectrum;
        spectrum.startNewSubPath (graph.getX(), graph.getBottom() + 1.0f);
        for (int i = 0; i < kNumBands; ++i)
            spectrum.lineTo (xOf (bandToHz ((float) i), graph),
                             juce::jmap (juce::jlimit (-95.0f, 0.0f, levels[(size_t) i]), -90.0f, 0.0f, graph.getBottom(), graph.getY()));
        spectrum.lineTo (graph.getRight(), graph.getBottom() + 1.0f);
        spectrum.closeSubPath();
        g.setColour (accent.withAlpha (0.22f * strength));
        g.fillPath (spectrum);

        if (state.hasReduction != 0)
        {
            // Gain reduction over the last seconds, from the top, 24 dB high
            juce::Path history;
            history.startNewSubPath (graph.getX(), graph.getY() - 1.0f);
            for (size_t i = 0; i < reduction.size(); ++i)
            {
                const float db = reduction[(newest + 1 + i) % reduction.size()];
                history.lineTo (graph.getX() + graph.getWidth() * (float) i / (float) (reduction.size() - 1),
                                graph.getY() + juce::jlimit (0.0f, 1.0f, -db / 24.0f) * graph.getHeight());
            }
            history.lineTo (graph.getRight(), graph.getY() - 1.0f);
            history.closeSubPath();
            g.setColour (c.clash.withAlpha (0.35f * strength));
            g.fillPath (history);
            g.setColour (c.clash.withAlpha (strength));
            g.strokePath (history, juce::PathStrokeType (1.0f));
            g.setFont (Fonts::getMono (10.0f));
            g.setColour (c.text.withAlpha (strength));
            g.drawText (ValueText::fixed (state.reductionDb, 1), graph.reduced (4.0f, 2.0f), juce::Justification::topRight, false);
        }

        if (state.hasCurve != 0)
        {
            g.setColour (c.textDim.withAlpha (0.4f));
            g.fillRect (graph.getX(), graph.getCentreY(), graph.getWidth(), 1.0f);
            juce::Path curve;
            for (int i = 0; i < kNumBands; ++i)
            {
                const juce::Point<float> p (xOf (bandToHz ((float) i), graph), yOf (state.curveDb[(size_t) i], state.curveRangeDb, graph));
                i == 0 ? curve.startNewSubPath (p) : curve.lineTo (p);
            }
            g.setColour (accent.withAlpha (strength));
            g.strokePath (curve, juce::PathStrokeType (1.6f));
        }

        for (int i = 0; i < (int) state.numHandles; ++i)
        {
            const auto& h = state.handles[(size_t) i];
            const float size = i == hoveredHandle || i == movingHandle ? 11.0f : 7.0f;
            const auto dot = juce::Rectangle<float> (size, size).withCentre (handlePosition (i));
            g.setColour (juce::Colour (h.colourARGB));
            if (h.bypassed != 0)
                g.drawEllipse (dot.reduced (0.7f), 1.4f);
            else
                g.fillEllipse (dot);
        }

        if (const int shown = movingHandle >= 0 ? movingHandle : hoveredHandle; shown >= 0 && shown < (int) state.numHandles)
        {
            const auto& h = state.handles[(size_t) shown];
            juce::String note = h.hz >= 1000.0f ? juce::String (h.hz / 1000.0f, 2) + " kHz" : juce::String (juce::roundToInt (h.hz)) + " Hz";
            if (h.gain != 0)
                note << "  " << ValueText::fixed (h.db, 1) << " dB";
            if (h.quality != 0 && graph.getWidth() > 200.0f)
                note << "  Q " << juce::String (h.q, 2);
            g.setFont (Fonts::getBody (11.0f));
            const auto box = graph.withTop (graph.getBottom() - 17.0f).withWidth (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), note) + 10.0f);
            g.setColour (c.background.withAlpha (0.85f));
            g.fillRect (box);
            g.setColour (c.text);
            g.drawText (note, box, juce::Justification::centred, false);
        }
    }

    void paintControl (juce::Graphics& g, int index, juce::Colour accent)
    {
        const auto& c = owner.colours;
        const auto& control = state.controls[(size_t) index];
        auto area = controlBounds (index).reduced (2.0f, 1.0f);
        const bool lit = index == movingControl || index == hoveredControl;

        g.setFont (Fonts::getBody (10.5f));
        g.setColour (c.textDim);
        g.drawText (fromChars (control.name), area.removeFromTop (13.0f), juce::Justification::centredLeft, true);

        area.removeFromBottom (1.0f);
        const bool on = control.kind == ControlState::toggle && control.normalised >= 0.5f;
        g.setColour (on ? accent.withAlpha (0.4f) : c.background);
        g.fillRoundedRectangle (area, 2.5f);
        if (control.kind == ControlState::knob)
        {
            // A bar below the text, from the default, so that what was changed stands out
            const auto bar = area.withTop (area.getBottom() - 3.0f);
            const float a = juce::jmin (control.normalised, control.defaultNormalised), b = juce::jmax (control.normalised, control.defaultNormalised);
            g.setColour (accent.withAlpha (0.5f));
            g.fillRect (bar.withX (bar.getX() + a * bar.getWidth()).withWidth (juce::jmax (1.5f, (b - a) * bar.getWidth())));
            g.setColour (accent);
            g.fillRect (juce::Rectangle<float> (bar.getX() + control.normalised * (bar.getWidth() - 3.0f), bar.getY(), 3.0f, bar.getHeight()));
        }
        g.setColour (lit ? c.accent.withAlpha (0.7f) : c.outline);
        g.drawRoundedRectangle (area, 2.5f, 1.0f);
        g.setFont (Fonts::getBody (11.0f));
        g.setColour (c.text);
        g.drawText (fromChars (control.text), area.reduced (3.0f, 0.0f).withTrimmedBottom (control.kind == ControlState::knob ? 2.0f : 0.0f), juce::Justification::centred, true);
    }

    CardSize layout = kSizes[1];
    float controlsTop = 0.0f;
    juce::Rectangle<float> graph;
    juce::Rectangle<int> titleArea, bypassArea, menuArea;
    bool isOwn = false;
    ClashMonitor::Bands levels {};
    std::array<float, 100> reduction {};    // 5 seconds
    size_t newest = 0;

    int movingControl = -1, movingHandle = -1, hoveredControl = -1, hoveredHandle = -1;
    float startValue = 0.0f;
    HandleState startHandle;
    juce::uint32 ownUntil = 0, flashUntil = 0;
    juce::String flashText;
};

//==============================================================================
/** One track: its name, and its plugins from left to right. */
class AllPluginsPanel::Row : public juce::Component
{
public:
    Row (AllPluginsPanel& p, ClashMonitor::TrackId t) : owner (p), track (t) {}

    void paint (juce::Graphics& g) override
    {
        const auto& c = owner.colours;
        auto area = getLocalBounds().removeFromLeft (kTrackWidth - kGap);
        g.setColour (c.raised.withAlpha (0.5f));
        g.fillRoundedRectangle (area.toFloat(), 4.0f);
        if (! colour.isTransparent())
        {
            g.setColour (colour);
            g.fillRoundedRectangle (area.removeFromLeft (5).toFloat().reduced (0.0f, 1.0f), 2.0f);
        }
        area.reduce (7, 5);
        g.setColour (isOwn ? c.accent : c.text);
        g.setFont (Fonts::getBold (12.5f));
        g.drawFittedText (name, area.removeFromTop (32), juce::Justification::topLeft, 2, 1.0f);
        g.setFont (Fonts::getBody (11.0f));
        g.setColour (pinned ? c.accent : c.textDim);
        g.drawText (pinned ? "Pinned" : isMouseOver() ? "Click to pin" : juce::String (cards.size()) + (cards.size() == 1 ? " plugin" : " plugins"),
                    area.removeFromTop (16), juce::Justification::centredLeft, true);
    }

    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseMove (const juce::MouseEvent& e) override { setComponentID (e.x < kTrackWidth ? "all.track" : ""); }
    void mouseExit (const juce::MouseEvent&) override  { repaint(); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.x < kTrackWidth)
            owner.togglePin (name);
        else
            owner.select (0, false);
    }

    /** Lays out the cards and returns the height they need. */
    int layOut (int width, const CardSize& size)
    {
        const int perLine = juce::jmax (1, (width - kTrackWidth + kGap) / (size.width + kGap));
        const int height = heightOf (size);
        for (size_t i = 0; i < cards.size(); ++i)
        {
            cards[i]->setLayout (size);
            cards[i]->setBounds (kTrackWidth + (int) i % perLine * (size.width + kGap), (int) i / perLine * (height + kGap), size.width, height);
        }
        const int lines = ((int) cards.size() + perLine - 1) / perLine;
        return juce::jmax (1, lines) * (height + kGap) - kGap;
    }

    AllPluginsPanel& owner;
    const ClashMonitor::TrackId track;
    juce::String name;
    juce::Colour colour;
    int hostIndex = -1;
    bool isOwn = false, pinned = false;
    std::vector<std::unique_ptr<Card>> cards;
};

struct AllPluginsPanel::Content : juce::Component
{
    explicit Content (AllPluginsPanel& p) : owner (p) {}
    void mouseDown (const juce::MouseEvent&) override { owner.select (0, false); }
    AllPluginsPanel& owner;
};

//==============================================================================
AllPluginsPanel::AllPluginsPanel (TrackLink& l, ClashColours c)
    : link (l), monitor (l), colours (c), content (std::make_unique<Content> (*this))
{
    setOpaque (true);       // so that nothing below it is painted
    title.setText ("All Plugins", juce::dontSendNotification);
    title.setFont (Fonts::getBold (14.0f));
    title.setColour (juce::Label::textColourId, colours.text);
    addAndMakeVisible (title);

    filter.setTextToShowWhenEmpty ("Filter by track name", colours.textDim);
    filter.setFont (Fonts::getBody (12.0f));
    filter.setColour (juce::TextEditor::backgroundColourId, colours.raised);
    filter.setColour (juce::TextEditor::textColourId, colours.text);
    filter.setColour (juce::TextEditor::outlineColourId, colours.outline);
    filter.onTextChange = [this] { refresh(); };
    filter.onEscapeKey = [this] { filter.clear(); refresh(); };
    filter.setComponentID ("all.filter");
    addAndMakeVisible (filter);

    kindButton.onClick = [this] { showKindMenu(); };
    kindButton.setComponentID ("all.kind");
    smaller.onClick = [this] { setSize (link.overview.size - 1); };
    larger.onClick = [this] { setSize (link.overview.size + 1); };
    smaller.setComponentID ("all.size");
    larger.setComponentID ("all.size");
    closeButton.onClick = [this] { if (onClose) onClose(); };
    closeButton.setComponentID ("all.close");
    for (auto* b : { &kindButton, &smaller, &larger, &closeButton })
        addAndMakeVisible (*b);

    viewport.setViewedComponent (content.get(), false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);
}

AllPluginsPanel::~AllPluginsPanel()
{
    stopTimer();
    rows.clear();
}

void AllPluginsPanel::visibilityChanged()
{
    if (isVisible())
    {
        refresh();
        startTimerHz (20);
    }
    else
    {
        stopTimer();
        rows.clear();
        selected.clear();
        maximised = 0;
    }
}

void AllPluginsPanel::setSize (int size)
{
    link.overview.size = juce::jlimit (0, kNumSizes - 1, size);
    layOutRows();
}

void AllPluginsPanel::setKind (int wanted)
{
    kind = wanted;
    kindButton.setButtonText (kind == 0 ? "All types" : nameOf ((PluginKind) kind));
    refresh();
}

void AllPluginsPanel::setFilter (const juce::String& trackName)
{
    filter.setText (trackName, false);
    refresh();
}

void AllPluginsPanel::mouseMagnify (const juce::MouseEvent&, float scale)
{
    if (scale > 1.05f || scale < 0.95f)
        setSize (link.overview.size + (scale > 1.0f ? 1 : -1));
}

bool AllPluginsPanel::keyPressed (const juce::KeyPress& key)
{
    if (key != juce::KeyPress::escapeKey)
        return false;
    if (maximised != 0)
        maximise (maximised);
    else if (! selected.empty())
        select (0, false);
    else if (onClose)
        onClose();
    return true;
}

//==============================================================================
AllPluginsPanel::Card* AllPluginsPanel::find (uint64_t id) const
{
    for (const auto& row : rows)
        for (const auto& card : row->cards)
            if (card->id == id)
                return card.get();
    return nullptr;
}

/** 0 selects nothing. */
void AllPluginsPanel::select (uint64_t id, bool add)
{
    const bool wasSelected = selected.count (id) != 0;
    if (! add)
        selected.clear();
    if (id != 0)
    {
        if (add && wasSelected)
            selected.erase (id);
        else
            selected.insert (id);
    }
    refresh();
}

/** One card in place of the list, or back to the list. */
void AllPluginsPanel::maximise (uint64_t id)
{
    maximised = maximised == id ? 0 : id;
    refresh();
    layOutRows();
}

void AllPluginsPanel::togglePin (const juce::String& track)
{
    auto& pinned = link.overview.pinned;
    if (pinned.contains (track))
        pinned.removeString (track);
    else
        pinned.add (track);
    refresh();
}

void AllPluginsPanel::showKindMenu()
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getLookAndFeel());
    menu.addItem ("All types", true, kind == 0, [this] { setKind (0); });
    menu.addSeparator();
    for (const auto& k : kKinds)
        menu.addItem (k.name, true, kind == (int) k.kind, [this, wanted = (int) k.kind] { setKind (wanted); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (kindButton).withDeletionCheck (*this));
}

void AllPluginsPanel::showCardMenu (Card& card, juce::Component* target)
{
    const auto id = card.id;
    const auto command = [this, id] (SettingsCommand::Type type, const juce::String& done)
    {
        return [this, id, type, done]
        {
            if (session.send (id, { type, 0, 0.0f, 0.0f }))
                if (auto* c = find (id); c != nullptr && done.isNotEmpty())
                    c->flash (done);
        };
    };

    juce::PopupMenu menu, presets, group;
    menu.setLookAndFeel (&getLookAndFeel());
    juce::String groupName;
    const auto endGroup = [&]
    {
        if (group.containsAnyActiveItems())
            presets.addSubMenu (groupName, group);
        group = {};
    };
    for (const auto& preset : session.getPresets (id))
    {
        const auto category = fromChars (preset.category), name = fromChars (preset.name);
        const auto wanted = preset.isFactory != 0 ? category : category == "User" ? juce::String ("My Presets") : "My Presets: " + category;
        if (wanted != groupName)
        {
            endGroup();
            groupName = wanted;
        }
        group.addItem (name, [this, id, name, factory = preset.isFactory != 0 ? 1.0f : 0.0f]
        {
            if (session.send (id, { SettingsCommand::loadPreset, hashOf (name), factory, 0.0f }))
                if (auto* c = find (id))
                    c->flash (name);
        });
    }
    endGroup();
    session.send (id, { SettingsCommand::listPresets, 0, 0.0f, 0.0f });     // for the next time

    menu.addSubMenu ("Load Preset", presets);
    menu.addItem ("Copy Settings", command (SettingsCommand::copySettings, "Copied"));
    menu.addItem ("Paste Settings", command (SettingsCommand::pasteSettings, {}));
    menu.addItem ("Reset", command (SettingsCommand::resetSettings, "Reset"));
    menu.addSeparator();
    menu.addItem ("Undo in This Plugin", command (SettingsCommand::undo, {}));
    menu.addItem ("Redo in This Plugin", command (SettingsCommand::redo, {}));
    menu.addSeparator();
    menu.addItem (maximised == id ? "Back to All" : "Show Large", [this, id] { maximise (id); });
    menu.addItem ("Select All of This Type", [this, wanted = card.kind]
    {
        selected.clear();
        for (const auto& row : rows)
            for (const auto& c : row->cards)
                if (c->kind == wanted)
                    selected.insert (c->id);
        refresh();
    });

    auto options = juce::PopupMenu::Options().withDeletionCheck (*this);
    if (target != nullptr)
        options = options.withTargetScreenArea (target->localAreaToGlobal (juce::Rectangle<int> (target->getWidth() - 60, 0, 60, kTitleHeight)));
    menu.showMenuAsync (options);
}

//==============================================================================
std::vector<AllPluginsPanel::Card*> AllPluginsPanel::peersOf (Card& card) const
{
    std::vector<Card*> peers { &card };
    if (selected.count (card.id) != 0)
        for (const auto& row : rows)
            for (const auto& c : row->cards)
                if (c.get() != &card && c->kind == card.kind && selected.count (c->id) != 0)
                    peers.push_back (c.get());
    return peers;
}

void AllPluginsPanel::changeControl (Card& from, int control, float normalised)
{
    const auto parameter = from.state.controls[(size_t) control].parameter;
    const bool absolute = from.state.controls[(size_t) control].kind != ControlState::knob;
    const float change = normalised - from.state.controls[(size_t) control].normalised;
    if (juce::exactlyEqual (change, 0.0f))
        return;

    for (auto* card : peersOf (from))
        for (uint32_t i = 0; i < card->state.numControls; ++i)
            if (auto& c = card->state.controls[i]; c.parameter == parameter)
            {
                const float value = absolute || card == &from ? normalised : juce::jlimit (0.0f, 1.0f, c.normalised + change);
                if (session.setNormalised (card->id, parameter, value))
                    c.normalised = value;
                card->hold();
                card->repaint();
            }
}

void AllPluginsPanel::finish (Card& from)
{
    for (auto* card : peersOf (from))
    {
        session.endGesture (card->id);
        card->hold();
    }
}

//==============================================================================
void AllPluginsPanel::refresh()
{
    session.update();
    monitor.update();

    // Tracks in the order of the session where the host tells it, else by name
    std::vector<const ClashMonitor::Track*> tracks;
    for (const auto& t : monitor.getTracks())
        tracks.push_back (&t);
    const auto& pinned = link.overview.pinned;
    std::sort (tracks.begin(), tracks.end(), [&] (auto* a, auto* b)
    {
        if (pinned.contains (a->name) != pinned.contains (b->name))
            return pinned.contains (a->name);
        if ((a->hostIndex >= 0) != (b->hostIndex >= 0))
            return a->hostIndex >= 0;
        if (a->hostIndex != b->hostIndex)
            return a->hostIndex < b->hostIndex;
        const int order = a->name.compareNatural (b->name);
        return order != 0 ? order < 0 : a->id < b->id;
    });

    bool moved = false;
    std::vector<std::unique_ptr<Row>> next;
    const auto wanted = filter.getText().trim();
    for (const auto* track : tracks)
    {
        if (wanted.isNotEmpty() && ! track->name.containsIgnoreCase (wanted))
            continue;
        std::vector<uint64_t> chain;
        for (const auto id : monitor.getChain (track->id))
            if (session.find (id) != nullptr && (kind == 0 || (int) monitor.getKindOf (id) == kind) && (maximised == 0 || maximised == id))
                chain.push_back (id);
        if (chain.empty())
            continue;

        // Keep the rows and cards that are still there
        auto old = std::find_if (rows.begin(), rows.end(), [&] (const auto& r) { return r != nullptr && r->track == track->id; });
        moved = moved || old == rows.end() || (size_t) (old - rows.begin()) != next.size();
        next.push_back (old != rows.end() ? std::move (*old) : std::make_unique<Row> (*this, track->id));
        auto& row = *next.back();
        if (row.getParentComponent() == nullptr)
            content->addAndMakeVisible (row);
        row.name = track->name;
        row.colour = track->colour;
        row.isOwn = track->isSelf;
        row.pinned = pinned.contains (track->name);

        // A card that is being dragged must not go to another place
        const bool busy = juce::Component::isMouseButtonDownAnywhere();
        std::vector<uint64_t> shown;
        for (const auto& c : row.cards)
            shown.push_back (c->id);
        if (shown != chain && ! (busy && std::is_permutation (shown.begin(), shown.end(), chain.begin(), chain.end())))
        {
            moved = true;
            std::vector<std::unique_ptr<Card>> cards;
            for (const auto id : chain)
            {
                auto it = std::find_if (row.cards.begin(), row.cards.end(), [id] (const auto& c) { return c != nullptr && c->id == id; });
                cards.push_back (it != row.cards.end() ? std::move (*it) : std::make_unique<Card> (*this, id, monitor.getKindOf (id)));
                if (cards.back()->getParentComponent() == nullptr)
                    row.addAndMakeVisible (*cards.back());
            }
            row.cards = std::move (cards);
        }
        for (auto& card : row.cards)
            card->update (session.find (card->id)->state, monitor.getLevelsOf (card->id), card->id == link.getId(), selected.count (card->id) != 0);
        row.repaint (0, 0, kTrackWidth, row.getHeight());
    }
    moved = moved || next.size() != rows.size();
    rows = std::move (next);

    if (maximised != 0 && rows.empty())
        maximised = 0;      // it was removed; the list comes back with the next update

    const auto newMessage = ! rows.empty() ? juce::String()
                          : wanted.isNotEmpty() || kind != 0 ? juce::String ("Nothing matches the filter") : juce::String ("Looking for plugins...");
    if (std::exchange (message, newMessage) != newMessage)
        repaint();
    if (moved)
        layOutRows();
}

void AllPluginsPanel::layOutRows()
{
    const int width = juce::jmax (1, viewport.getWidth() - viewport.getScrollBarThickness());
    auto size = kSizes[(size_t) juce::jlimit (0, kNumSizes - 1, link.overview.size)];
    if (maximised != 0)
        size = { width - kTrackWidth, juce::jmax (120, viewport.getHeight() - kTitleHeight - 3 * kControlHeight - kGap - 8), 4, 3 };

    int y = 0;
    for (auto& row : rows)
    {
        const int height = row->layOut (width, size);
        row->setBounds (0, y, width, height);
        y += height + kGap + 4;
    }
    content->setSize (width, juce::jmax (y, viewport.getHeight()));
}

void AllPluginsPanel::paint (juce::Graphics& g)
{
    g.fillAll (colours.background);
    if (message.isNotEmpty())
    {
        g.setColour (colours.textDim);
        g.setFont (Fonts::getBody (13.0f));
        g.drawText (message, viewport.getBounds(), juce::Justification::centred, true);
    }
}

void AllPluginsPanel::resized()
{
    auto bounds = getLocalBounds().reduced (8, 0);
    auto header = bounds.removeFromTop (kHeaderHeight).reduced (0, 7);
    title.setBounds (header.removeFromLeft (90));
    closeButton.setBounds (header.removeFromRight (24));
    header.removeFromRight (12);
    larger.setBounds (header.removeFromRight (24));
    header.removeFromRight (2);
    smaller.setBounds (header.removeFromRight (24));
    header.removeFromRight (12);
    kindButton.setBounds (header.removeFromRight (96));
    header.removeFromRight (12);
    filter.setBounds (header.removeFromLeft (juce::jmin (240, header.getWidth())));
    viewport.setBounds (bounds.withTrimmedBottom (6));
    layOutRows();
}

//==============================================================================
std::vector<AllPluginsPanel::CardInfo> AllPluginsPanel::getCards() const
{
    std::vector<CardInfo> cards;
    for (const auto& row : rows)
        for (const auto& c : row->cards)
            cards.push_back ({ c->id, row->name, c->kind, c.get(), selected.count (c->id) != 0 });
    return cards;
}

juce::Rectangle<float> AllPluginsPanel::getControlBounds (uint64_t id, int control) const
{
    const auto* card = find (id);
    return card != nullptr ? card->controlBounds (control) : juce::Rectangle<float>();
}

juce::Point<float> AllPluginsPanel::getHandlePosition (uint64_t id, int handle) const
{
    const auto* card = find (id);
    return card != nullptr ? card->handlePosition (handle) : juce::Point<float>();
}

} // namespace pfs
