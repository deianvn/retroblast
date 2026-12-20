#pragma once

#include <SDL3/SDL.h>

namespace retroblast::platform {

// Exposes the shared SDL3 window and renderer backing the kit2d external backend
// so RetroBlast's streaming emulator framebuffer and kit2d UI draw into the same
// GPU swapchain without coupling emulator timing to kit2d::Window::loop().
class Kit2dSdlBridge {
public:
    static SDL_Window* activeWindow() noexcept;
    static SDL_Renderer* activeRenderer() noexcept;
    static bool isInitialized() noexcept;
};

} // namespace retroblast::platform
