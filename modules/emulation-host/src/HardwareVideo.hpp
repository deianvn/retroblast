#pragma once
#include "retroblast/host/LibretroHost.hpp"

namespace retroblast::host {
    struct LibretroHost::HardwareVideo {
        kit2d::OffscreenGlContext context;
        retro_hw_render_callback callbacks;
        std::unique_ptr<kit2d::OffscreenGlContext::Binding> loadingBinding;
        bool initialized{false};
        unsigned width{}, height{};

        HardwareVideo(const kit2d::GlContextConfig &config, const retro_hw_render_callback &callback)
            : context(config), callbacks(callback),
              loadingBinding(std::make_unique<kit2d::OffscreenGlContext::Binding>(context)) {}
        void initialize(unsigned width, unsigned height) {
            resize(width, height);
            callbacks.context_reset();
            initialized = true;
            loadingBinding.reset();
        }
        void resize(unsigned w, unsigned h) {
            context.setFramebufferSize(w, h);
            width = w;
            height = h;
        }
        void destroy() {
            if (initialized && callbacks.context_destroy)
                callbacks.context_destroy();
            initialized = false;
        }
    };
} // namespace retroblast::host
