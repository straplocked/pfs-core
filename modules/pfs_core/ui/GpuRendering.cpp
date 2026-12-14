/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

namespace pfs
{

namespace
{
    constexpr int kProbeIntervalMs = 250;
    constexpr int kProbeMaxAttempts = 8;   // ~2 seconds
}

GpuRendering::GpuRendering() = default;

GpuRendering::~GpuRendering()
{
    detach();
}

bool GpuRendering::isDisabledByEnvironment( const char* disableEnvVar )
{
    if ( disableEnvVar == nullptr )
        return false;

    if ( const char* raw = std::getenv( disableEnvVar ) )
        return juce::String( raw ).trim() != "0";

    return false;
}

bool GpuRendering::attach( juce::Component& editor, const char* disableEnvVar, juce::Colour clearColour )
{
    detach();

    if ( isDisabledByEnvironment( disableEnvVar ) )
        return false;

    target = &editor;
    renderer.clearColour = clearColour;
    context.setRenderer( &renderer );
    context.setComponentPaintingEnabled( true );
    context.setContinuousRepainting( false );
    context.setMultisamplingEnabled( true );
    context.attachTo( editor );
    attached = true;
    probeAttempts = 0;

    // Attaching does not guarantee the context comes up (broken drivers,
    // headless machines), so check back and fall back to software if not.
    startTimer( kProbeIntervalMs );
    return true;
}

void GpuRendering::detach()
{
    stopTimer();

    if ( ! attached )
        return;

    context.detach();
    context.setRenderer( nullptr );
    attached = false;
}

void GpuRendering::timerCallback()
{
    if ( isRunning() )
    {
        stopTimer();
        return;
    }

    if ( ++probeAttempts < kProbeMaxAttempts )
        return;

    detach();

    if ( target != nullptr )
        target->repaint();

    if ( onFallBackToSoftware )
        onFallBackToSoftware();
}

void GpuRendering::Renderer::renderOpenGL()
{
    juce::OpenGLHelpers::clear( clearColour );
}

} // namespace pfs
