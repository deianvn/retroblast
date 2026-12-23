#include "HardwareVideo.hpp"
#include <stdexcept>

namespace retroblast::host {
    bool LibretroHost::configureHardware(retro_hw_render_callback *callback) {
        if (!callback || !callback->context_reset || hardware_)
            return false;
        kit2d::GlContextConfig config;
        config.depth = callback->depth;
        config.stencil = callback->stencil;
        if (callback->context_type == RETRO_HW_CONTEXT_OPENGL_CORE) {
            config.major = callback->version_major;
            config.minor = callback->version_minor;
        } else if (callback->context_type == RETRO_HW_CONTEXT_OPENGLES3) {
            config.api = kit2d::GlApi::Embedded;
            config.major = 3;
            config.minor = 0;
        } else {
            hardwareError_ = "Unsupported libretro hardware context (OpenGL Core / ES 3.0 required)";
            emitLog(RETRO_LOG_ERROR, hardwareError_);
            return false;
        }
        try {
            hardware_ = std::make_unique<HardwareVideo>(config, *callback);
            callback->get_current_framebuffer = &LibretroHost::hardwareFramebufferThunk;
            callback->get_proc_address = &LibretroHost::hardwareProcThunk;
            return true;
        } catch (const std::runtime_error &error) {
            hardwareError_ = error.what();
            emitLog(RETRO_LOG_ERROR, hardwareError_);
            return false;
        }
    }

    std::unique_ptr<kit2d::OffscreenGlContext::Binding> LibretroHost::bindHardware() {
        if (!hardware_)
            return {};
        try {
            return std::make_unique<kit2d::OffscreenGlContext::Binding>(hardware_->context);
        } catch (const std::runtime_error &error) {
            hardwareError_ = error.what();
            emitLog(RETRO_LOG_ERROR, hardwareError_);
            shutdownRequested_.store(true);
            return {};
        }
    }

    bool LibretroHost::initializeHardware(std::string *errorOut) {
        if (!hardware_)
            return true;
        try {
            hardware_->initialize(avInfo_.geometry.max_width, avInfo_.geometry.max_height);
#if defined(__ANDROID__) && !defined(NDEBUG)
            kit2d::OffscreenGlContext::Binding binding(hardware_->context);
            auto getInteger = reinterpret_cast<void (*)(unsigned, int*)>(
                hardware_->context.getProcAddress("glGetIntegerv"));
            int major {}, minor {};
            getInteger(0x821b /* MAJOR_VERSION */, &major);
            getInteger(0x821c /* MINOR_VERSION */, &minor);
            if (major > 3 || (major == 3 && minor >= 2)) {
                using DebugCallback = void (*)(unsigned, unsigned, unsigned, unsigned, int,
                    const char*, const void*);
                auto setCallback = reinterpret_cast<void (*)(DebugCallback, const void*)>(
                    hardware_->context.getProcAddress("glDebugMessageCallback"));
                auto enable = reinterpret_cast<void (*)(unsigned)>(
                    hardware_->context.getProcAddress("glEnable"));
                if (setCallback && enable) {
                    setCallback([](unsigned, unsigned type, unsigned, unsigned, int,
                        const char* message, const void* user) {
                        if (type == 0x824c /* DEBUG_TYPE_ERROR */)
                            static_cast<LibretroHost*>(const_cast<void*>(user))->emitLog(
                                RETRO_LOG_ERROR, std::string("GPU driver: ") + message);
                    }, this);
                    enable(0x92e0 /* DEBUG_OUTPUT */);
                    enable(0x8242 /* DEBUG_OUTPUT_SYNCHRONOUS */);
                }
            }
#endif
            return true;
        } catch (const std::runtime_error &error) {
            hardwareError_ = error.what();
            emitLog(RETRO_LOG_ERROR, hardwareError_);
            if (errorOut)
                *errorOut = hardwareError_;
            return false;
        }
    }

    void LibretroHost::captureHardwareFrame(unsigned width, unsigned height) {
        try {
            if (!hardware_ || !hardware_->initialized)
                throw std::runtime_error("Core submitted a hardware frame without an initialized GPU context");
            if (hardware_->width != width || hardware_->height != height) {
                // Some cores report a new resolution only with the first rendered
                // frame. Resize now and keep the previous image until the next draw.
                hardware_->resize(width, height);
                emitLog(RETRO_LOG_INFO, "Resized the core's offscreen framebuffer");
                return;
            }
            auto pixels = hardware_->context.readRgba(width, height, hardware_->callbacks.bottom_left_origin);
            videoBuffer_.submitRgbaFrame(std::move(pixels), width, height, timingInfo_.aspectRatio);
        } catch (const std::runtime_error &error) {
            hardwareError_ = error.what();
            emitLog(RETRO_LOG_ERROR, hardwareError_);
            shutdownRequested_.store(true);
        }
    }

    bool LibretroHost::resizeHardware(unsigned width, unsigned height) {
        if (!hardware_ || !hardware_->initialized)
            return true;
        try {
            hardware_->resize(width, height);
            return true;
        } catch (const std::runtime_error &error) {
            hardwareError_ = error.what();
            emitLog(RETRO_LOG_ERROR, hardwareError_);
            shutdownRequested_.store(true);
            return false;
        }
    }

    void LibretroHost::unloadGameLocked() {
        {
            auto binding = bindHardware();
            if (!hardware_ || binding) {
                if (state_.load() == HostState::GameLoadedPaused || state_.load() == HostState::Running)
                    backend_->api().retro_unload_game();
                if (hardware_)
                    hardware_->destroy();
            }
        }
        hardware_.reset();
        state_.store(HostState::CoreLoaded);
    }
} // namespace retroblast::host
