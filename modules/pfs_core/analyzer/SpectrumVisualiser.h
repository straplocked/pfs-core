/*
 * PFS shared spectrum visualiser (Advanced EQ / Compressor / MB)
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * This file is kept identical across the Advanced plugin repositories.
 * Spec: advanced-vst-design-system/handoff/specs/analyzer.md
 * If you change it, copy it to the other plugins too.
 */
#pragma once

#include <juce_graphics/juce_graphics.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#include "../ui/Fonts.h"

namespace pfs
{

/**
 * UI-thread spectrum visualiser with the house analyser look:
 *
 *  - gradient-filled spectrum body with a crisp top edge
 *  - fading "ghost" trails of recent frames, so movement reads at a glance
 *  - slow-falling peak-hold line
 *  - freeze (hold-to-capture) with labelled peaks (frequency + note name)
 *
 * Feed it log-spaced dB values (one per display point, display point i sits at
 * x = i / (n - 1) across the area) once per new FFT frame, call tick() once per
 * UI timer tick, and paint() it into any rectangle. No allocation after
 * prepare(); everything runs on the message thread.
 */
class SpectrumVisualiser
{
public:
    struct Style
    {
        juce::Colour accent        { 0xff7aff3a };  // tokens: accent lime
        juce::Colour peakColour    { 0xff8a8a8a };  // tokens: fg-dim
        juce::Colour labelColour   { 0xfff5f5f5 };  // tokens: fg
        float fillTopAlpha    = 0.30f;
        float fillBottomAlpha = 0.02f;
        float strokeAlpha     = 0.90f;
        float strokeWidth     = 1.25f;
        float trailAlpha      = 0.38f;   // alpha of the newest trail; older ones fade to 0
        float peakAlpha       = 0.45f;
        bool  fill            = true;
        bool  trails          = true;
        bool  peakHold        = true;
        float minLabelHz      = 30.0f;   // ignore sub-bass rumble when labelling peaks
        float exactNoteAboveHz = 200.0f; // below this, FFT resolution is too coarse to name notes: show "~110 Hz" only
        juce::Point<float> badgeOffset { 8.0f, 8.0f }; // HOLD badge position from the top-left
    };

    struct Peak
    {
        int   index = 0;
        float dB    = 0.0f;
        float position = 0.0f;   // refined (fractional) display-point position
    };

    static constexpr int kNumTrails = 6;

    void prepare (int numDisplayPoints, float minDB, float maxDB)
    {
        numPoints = juce::jmax (2, numDisplayPoints);
        dbMin = minDB;
        dbMax = maxDB;

        levels.assign ((size_t) numPoints, dbMin);
        peaks.assign ((size_t) numPoints, dbMin);
        for (auto& t : trails)
            t.assign ((size_t) numPoints, dbMin);

        trailHead = 0;
        trailCount = 0;
        trailTimer = 0.0f;
        hasData = false;
    }

    /** Extra smoothing applied here: 0 = none (data is pre-smoothed),
     *  up to 0.99 = very slow release. Attack is always fast. */
    void setSmoothing (float releaseCoeff) { smoothing = juce::jlimit (0.0f, 0.99f, releaseCoeff); }

    /** Push one new frame of log-spaced dB values (length must be numPoints). */
    void pushFrame (const float* dB, int n)
    {
        if (frozen || dB == nullptr)
            return;

        n = juce::jmin (n, numPoints);

        for (int i = 0; i < n; ++i)
        {
            const float target = juce::jlimit (dbMin, dbMax, dB[i]);
            float& cur = levels[(size_t) i];

            if (! hasData || smoothing <= 0.0f)
                cur = target;
            else if (target > cur)
                cur += (1.0f - smoothing * 0.5f) * (target - cur);
            else
                cur += (1.0f - smoothing) * (target - cur);
        }

        hasData = true;
    }

    /** Optionally pass the raw FFT frame (dB per linear bin) that produced the
     *  latest pushFrame(). Peak labels then refine their frequency from the
     *  raw bins, which is far more accurate in the bass than the display
     *  points. Copied (no allocation once reserved); ignored while frozen. */
    void pushRawBins (const float* binsDb, int numBins, float binWidthHz)
    {
        if (frozen || binsDb == nullptr || numBins < 3 || binWidthHz <= 0.0f)
            return;
        rawBins.assign (binsDb, binsDb + numBins);
        rawBinWidth = binWidthHz;
    }

    /** Advance peak-hold decay and trail capture. Call once per UI tick. */
    void tick (float dtSeconds)
    {
        if (frozen || ! hasData)
            return;

        // Peak hold: jump up, fall at a steady rate
        const float fall = kPeakFallDbPerSec * dtSeconds;
        for (int i = 0; i < numPoints; ++i)
        {
            float& p = peaks[(size_t) i];
            p = juce::jmax (levels[(size_t) i], p - fall, dbMin);
        }

        // Trails: snapshot every kTrailInterval seconds
        trailTimer += dtSeconds;
        if (trailTimer >= kTrailInterval)
        {
            trailTimer = 0.0f;
            trailHead = (trailHead + 1) % kNumTrails;
            trails[(size_t) trailHead] = levels;
            trailCount = juce::jmin (trailCount + 1, kNumTrails);
        }
    }

    void setFrozen (bool shouldFreeze) { frozen = shouldFreeze; }
    bool isFrozen() const { return frozen; }

    /** Clears levels to silence (e.g. when the analyser is switched off). */
    void clear() { prepare (numPoints, dbMin, dbMax); rawBins.clear(); }

    int getNumPoints() const { return numPoints; }
    bool hasAnyData() const { return hasData; }
    const std::vector<float>& getLevels() const { return levels; }
    const std::vector<float>& getPeakHold() const { return peaks; }

    /** Trail by age: 0 = newest. Returns nullptr if not captured yet. */
    const std::vector<float>* getTrail (int age) const
    {
        if (age < 0 || age >= trailCount)
            return nullptr;
        return &trails[(size_t) ((trailHead - age + kNumTrails) % kNumTrails)];
    }

    /** Alpha multiplier for a trail of the given age (newest = 1). */
    static float trailFade (int age)
    {
        const float t = 1.0f - (float) (age + 1) / (float) (kNumTrails + 1);
        return t * t;
    }

    /** Normalised Y (0 = top, 1 = bottom) for a dB value. */
    float dbToNormY (float dB) const
    {
        return 1.0f - (juce::jlimit (dbMin, dbMax, dB) - dbMin) / (dbMax - dbMin);
    }

    /** Strongest local maxima, at least minSpacing points apart and
     *  minProminenceDb above the floor. Sorted loudest first. */
    std::vector<Peak> findPeaks (int maxPeaks, float minAboveFloorDb = 30.0f, int minSpacing = 12) const
    {
        std::vector<Peak> found;
        const float floorDb = dbMin + minAboveFloorDb;

        for (int i = 1; i < numPoints - 1; ++i)
        {
            const float v = levels[(size_t) i];
            if (v < floorDb || v < levels[(size_t) (i - 1)] || v < levels[(size_t) (i + 1)])
                continue;
            // Parabolic interpolation for a sub-point peak position and level
            const float a = levels[(size_t) (i - 1)], c = levels[(size_t) (i + 1)];
            const float denom = a - 2.0f * v + c;
            float offset = 0.0f;
            if (std::abs (denom) > 1.0e-6f)
                offset = juce::jlimit (-0.5f, 0.5f, 0.5f * (a - c) / denom);
            found.push_back ({ i, v - 0.25f * (a - c) * offset, (float) i + offset });
        }

        std::sort (found.begin(), found.end(), [] (const Peak& a, const Peak& b) { return a.dB > b.dB; });

        std::vector<Peak> result;
        for (const auto& p : found)
        {
            bool tooClose = false;
            for (const auto& r : result)
                if (std::abs (r.index - p.index) < minSpacing)
                    tooClose = true;

            if (! tooClose)
                result.push_back (p);

            if ((int) result.size() >= maxPeaks)
                break;
        }
        return result;
    }

    //==========================================================================
    // Software painting

    /** Paints trails, body and peak hold into `area`. */
    void paint (juce::Graphics& g, juce::Rectangle<float> area, const Style& style) const
    {
        if (! hasData || area.isEmpty())
            return;

        if (style.trails && ! frozen)
        {
            // Trails are faint 1 px ghosts: draw them at about one point per
            // 3 px (keeping the loudest point of each group, so peaks stay)
            // instead of every display point. On macOS each stroked point
            // costs, and 2 analyzers x 6 trails was most of the analyzer's CPU.
            const int step = juce::jmax (1, juce::roundToInt ((float) numPoints / juce::jmax (1.0f, area.getWidth() / 3.0f)));
            for (int age = trailCount - 1; age >= 0; --age)
                if (auto* t = getTrail (age))
                {
                    g.setColour (style.accent.withAlpha (style.trailAlpha * trailFade (age)));
                    g.strokePath (makeLine (*t, area, step), juce::PathStrokeType (1.0f));
                }
        }

        auto line = makeLine (levels, area);

        if (style.fill)
        {
            juce::Path fillPath (line);
            fillPath.lineTo (area.getRight(), area.getBottom());
            fillPath.lineTo (area.getX(), area.getBottom());
            fillPath.closeSubPath();

            juce::ColourGradient grad (style.accent.withAlpha (style.fillTopAlpha), 0.0f, area.getY(),
                                       style.accent.withAlpha (style.fillBottomAlpha), 0.0f, area.getBottom(),
                                       false);
            g.setGradientFill (grad);
            g.fillPath (fillPath);
        }

        g.setColour (style.accent.withAlpha (style.strokeAlpha));
        g.strokePath (line, juce::PathStrokeType (style.strokeWidth, juce::PathStrokeType::curved,
                                                  juce::PathStrokeType::rounded));

        if (style.peakHold)
        {
            g.setColour (style.peakColour.withAlpha (style.peakAlpha));
            g.strokePath (makeLine (peaks, area), juce::PathStrokeType (1.0f));
        }
    }

    /** Draws the "HOLD" badge and labelled peaks while frozen.
     *  freqForIndex maps a display point index to Hz. */
    template <typename FreqForIndex>
    void paintFrozenOverlay (juce::Graphics& g, juce::Rectangle<float> area, const Style& style,
                             FreqForIndex&& freqForIndex, int maxPeaks = 5) const
    {
        if (! frozen || ! hasData || area.isEmpty())
            return;

        // Badge
        auto badge = juce::Rectangle<float> (area.getX() + style.badgeOffset.x, area.getY() + style.badgeOffset.y, 46.0f, 16.0f);
        g.setColour (style.accent.withAlpha (0.18f));
        g.fillRoundedRectangle (badge, 3.0f);
        g.setColour (style.accent);
        g.drawRoundedRectangle (badge, 3.0f, 1.0f);
        g.setFont (Fonts::getBold (10.0f));
        g.drawText ("HOLD", badge, juce::Justification::centred, false);

        // Peaks: label the loudest, ignoring sub-bass rumble, then lay the
        // labels out left to right, stacking upward when they would collide.
        g.setFont (Fonts::getBody (10.0f));

        auto freqAt = [&] (float position)
        {
            const int lo = juce::jlimit (0, numPoints - 2, (int) std::floor (position));
            const float frac = juce::jlimit (0.0f, 1.0f, position - (float) lo);
            const float f0 = juce::jmax (1.0f, (float) freqForIndex (lo));
            const float f1 = juce::jmax (1.0f, (float) freqForIndex (lo + 1));
            return f0 * std::pow (f1 / f0, frac);   // display points are log-spaced
        };

        std::vector<Peak> chosen;
        // Spacing ~ a semitone, so chord tones each get a label (labels stack)
        for (const auto& p : findPeaks (maxPeaks * 3, 30.0f, juce::jmax (3, numPoints / 128)))
        {
            if (freqAt (p.position) < style.minLabelHz)
                continue;
            chosen.push_back (p);
            if ((int) chosen.size() >= maxPeaks)
                break;
        }
        std::sort (chosen.begin(), chosen.end(), [] (const Peak& a, const Peak& b) { return a.position < b.position; });

        // Refine each peak's frequency; if two peaks land on the same raw
        // bin, the quieter one keeps its display-curve estimate instead.
        std::vector<float> labelHz;
        for (const auto& p : chosen)
        {
            float hz = refineFromRawBins (freqAt (p.position));
            for (size_t k = 0; k < labelHz.size(); ++k)
            {
                if (std::abs (labelHz[k] - hz) < juce::jmax (1.0f, rawBinWidth))
                {
                    const bool thisIsQuieter = p.dB < chosen[k].dB;
                    if (thisIsQuieter)
                        hz = freqAt (p.position);
                    else
                        labelHz[k] = freqAt (chosen[k].position);
                }
            }
            labelHz.push_back (hz);
        }

        const float labelH = 15.0f;
        std::vector<juce::Rectangle<float>> placed;

        // Peak dots are obstacles too, so a label never hides another peak
        for (const auto& p : chosen)
        {
            const float dx = area.getX() + p.position / (float) (numPoints - 1) * area.getWidth();
            const float dy = area.getY() + dbToNormY (p.dB) * area.getHeight();
            placed.push_back ({ dx - 4.0f, dy - 4.0f, 8.0f, 8.0f });
        }

        for (size_t pi = 0; pi < chosen.size(); ++pi)
        {
            const auto& p = chosen[pi];
            const float hz = labelHz[pi];
            const float x = area.getX() + p.position / (float) (numPoints - 1) * area.getWidth();
            const float y = area.getY() + dbToNormY (p.dB) * area.getHeight();

            g.setColour (style.accent.withAlpha (0.35f));
            g.drawVerticalLine ((int) x, y + 4.0f, area.getBottom());
            g.setColour (style.accent);
            g.fillEllipse (x - 3.0f, y - 3.0f, 6.0f, 6.0f);

            // Only name notes where the analysis can resolve semitones; in the
            // bass a wrong name is worse than none.
            const auto text = hz >= style.exactNoteAboveHz
                ? formatFrequency (hz) + "  " + noteName (hz) + "  " + juce::String (p.dB, 1) + " dB"
                : "~" + formatFrequency (hz) + "  " + juce::String (p.dB, 1) + " dB";
            const float w = (float) juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), text) + 12.0f;

            auto label = juce::Rectangle<float> (x - w * 0.5f, y - 8.0f - labelH, w, labelH)
                             .constrainedWithin (area.reduced (2.0f));

            // Move up until it no longer overlaps a placed label (or the badge)
            for (int guard = 0; guard < 12; ++guard)
            {
                bool hit = label.intersects (badge.expanded (2.0f));
                for (const auto& r : placed)
                    hit = hit || label.intersects (r.expanded (2.0f));
                if (! hit)
                    break;
                label = label.translated (0.0f, -(labelH + 3.0f));
                if (label.getY() < area.getY() + 2.0f)   // out of room above: try below the dot
                    label = label.withY (juce::jmin (y + 8.0f + (float) guard * (labelH + 3.0f),
                                                     area.getBottom() - labelH - 2.0f));
            }
            placed.push_back (label);

            // Leader from label to dot when the label had to move away
            if (label.getBottom() < y - 9.0f || label.getY() > y + 9.0f)
            {
                g.setColour (style.accent.withAlpha (0.5f));
                const float ly = label.getBottom() < y ? label.getBottom() : label.getY();
                g.drawLine (juce::jlimit (label.getX(), label.getRight(), x), ly, x, y, 1.0f);
            }

            g.setColour (juce::Colours::black.withAlpha (0.72f));
            g.fillRoundedRectangle (label, 3.0f);
            g.setColour (style.labelColour);
            g.drawText (text, label, juce::Justification::centred, false);
        }
    }

    //==========================================================================
    // Helpers

    /** Resamples linear FFT bins (dB) onto log-spaced display frequencies. */
    static void resampleBins (const float* binsDb, int numBins, float binWidthHz,
                              const std::vector<float>& displayFreqs, float floorDb,
                              std::vector<float>& out)
    {
        out.resize (displayFreqs.size());
        for (size_t i = 0; i < displayFreqs.size(); ++i)
        {
            const float binPos = displayFreqs[i] / binWidthHz;
            const int lo = (int) binPos;
            const float frac = binPos - (float) lo;

            if (lo < 0 || numBins < 2)
                out[i] = floorDb;
            else if (lo + 1 >= numBins)
                out[i] = binsDb[numBins - 1];
            else
                out[i] = binsDb[lo] * (1.0f - frac) + binsDb[lo + 1] * frac;
        }
    }

    static juce::String formatFrequency (float hz)
    {
        if (hz >= 1000.0f)
            return juce::String (hz / 1000.0f, hz >= 10000.0f ? 1 : 2) + " kHz";
        return juce::String (juce::roundToInt (hz)) + " Hz";
    }

    static juce::String noteName (float hz)
    {
        if (hz <= 0.0f)
            return {};
        static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const int midi = juce::roundToInt (69.0f + 12.0f * std::log2 (hz / 440.0f));
        if (midi < 0)
            return {};
        return juce::String (names[midi % 12]) + juce::String (midi / 12 - 1);
    }

private:
    /** Polyline through the data. With step > 1, each group of `step` points
     *  becomes one point at the group's centre with the group's highest level. */
    juce::Path makeLine (const std::vector<float>& data, juce::Rectangle<float> area, int step = 1) const
    {
        juce::Path p;
        p.preallocateSpace ((numPoints / juce::jmax (1, step) + 2) * 3);
        bool first = true;
        for (int i = 0; i < numPoints; i += step)
        {
            const int end = juce::jmin (numPoints, i + step);
            float level = data[(size_t) i];
            for (int k = i + 1; k < end; ++k)
                level = juce::jmax (level, data[(size_t) k]);

            const float centre = step == 1 ? (float) i : 0.5f * (float) (i + end - 1);
            const float x = area.getX() + centre / (float) (numPoints - 1) * area.getWidth();
            const float y = area.getY() + dbToNormY (level) * area.getHeight();
            if (first)
                p.startNewSubPath (x, y);
            else
                p.lineTo (x, y);
            first = false;
        }
        return p;
    }

    static constexpr float kPeakFallDbPerSec = 9.0f;
    static constexpr float kTrailInterval = 0.05f;   // 20 snapshots/s -> trails span ~0.3 s

    int numPoints = 2;
    float dbMin = -100.0f, dbMax = 6.0f;
    float smoothing = 0.0f;
    bool frozen = false;
    bool hasData = false;

    std::vector<float> levels, peaks;
    std::vector<float> rawBins;
    float rawBinWidth = 0.0f;

    /** Refines a peak frequency from the raw FFT bins: strongest bin within
     *  hill-climbed from the estimate (nearest local maximum), then parabolic interpolation on its dB
     *  neighbours (accurate to a fraction of a bin with a Hann window). */
    float refineFromRawBins (float approxHz) const
    {
        const int n = (int) rawBins.size();
        if (n < 3 || rawBinWidth <= 0.0f)
            return approxHz;

        // Hill-climb from the estimate to the *nearest* local maximum, so a
        // quieter note never borrows a louder neighbour's bin. Stay within
        // about half a semitone (at least 1 bin) of the estimate.
        const int centre = juce::jlimit (1, n - 2, juce::roundToInt (approxHz / rawBinWidth));
        const int radius = juce::jmax (1, (int) std::ceil (approxHz * 0.03f / rawBinWidth));
        int best = centre;
        for (int step = 0; step < radius; ++step)
        {
            const int up = juce::jmin (n - 2, best + 1), down = juce::jmax (1, best - 1);
            const float here = rawBins[(size_t) best];
            if (rawBins[(size_t) up] > here && rawBins[(size_t) up] >= rawBins[(size_t) down])
                best = up;
            else if (rawBins[(size_t) down] > here)
                best = down;
            else
                break;
        }
        if (std::abs (best - centre) > radius)
            return approxHz;

        const float a = rawBins[(size_t) (best - 1)], v = rawBins[(size_t) best], c = rawBins[(size_t) (best + 1)];
        const float denom = a - 2.0f * v + c;
        const float offset = std::abs (denom) > 1.0e-6f ? juce::jlimit (-0.5f, 0.5f, 0.5f * (a - c) / denom) : 0.0f;
        return ((float) best + offset) * rawBinWidth;
    }
    std::array<std::vector<float>, kNumTrails> trails;
    int trailHead = 0, trailCount = 0;
    float trailTimer = 0.0f;
};

} // namespace pfs
