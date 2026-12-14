/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

namespace pfs
{

/**
 * Moves an editor's painting onto the GPU.
 *
 * Attaches a juce::OpenGLContext to the editor with component painting
 * enabled, so JUCE rasterises every child component (paths, gradients,
 * images, text) through its OpenGL Graphics backend instead of the CPU
 * software renderer. Nothing in the components has to change.
 *
 * Safety nets:
 *  - The environment variable named in attach() (e.g. ADVANCED_MB_DISABLE_OPENGL)
 *    set to anything but "0" keeps the software path.
 *  - If the GL context has not come up within ~2 s the attachment detaches
 *    itself and the editor repaints in software, so a broken driver can never
 *    leave a blank window.
 *
 * Usage: a member of the editor; call attach (*this, "..._DISABLE_OPENGL") at
 * the end of the constructor and detach() first thing in the destructor.
 */
class GpuRendering : private juce::Timer
{
public:
    GpuRendering();
    ~GpuRendering() override;

    /** Attaches to the editor unless disabled by the environment variable.
     *  @param clearColour  colour the GL frame is cleared to before the
     *                      component tree is painted over it.
     *  Returns true if a context was attached. */
    bool attach (juce::Component& editor, const char* disableEnvVar,
                 juce::Colour clearColour = juce::Colours::black);

    /** Detaches the context (safe to call more than once). */
    void detach();

    /** True while a GL context is attached (it may still be starting up). */
    bool isAttached() const noexcept { return attached; }

    /** True once the GL context is running and painting the editor. */
    bool isRunning() const noexcept { return renderer.ready.load (std::memory_order_acquire); }

    /** Called on the message thread if GL failed and the editor fell back to software. */
    std::function<void()> onFallBackToSoftware;

    /** Returns true if the named environment variable asks for software rendering. */
    static bool isDisabledByEnvironment (const char* disableEnvVar);

private:
    struct Renderer : juce::OpenGLRenderer
    {
        void newOpenGLContextCreated() override { ready.store (true, std::memory_order_release); }
        void renderOpenGL() override;
        void openGLContextClosing() override { ready.store (false, std::memory_order_release); }

        std::atomic<bool> ready { false };
        juce::Colour clearColour;
    };

    void timerCallback() override;

    juce::OpenGLContext context;
    Renderer renderer;
    juce::Component* target = nullptr;
    bool attached = false;
    int probeAttempts = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GpuRendering)
};

} // namespace pfs
