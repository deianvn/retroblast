#pragma once

#include <libretro.h>

#include <memory>
#include <string>

namespace retroblast::host {

struct CoreApi {
    void (*retro_init)(void) { nullptr };
    void (*retro_deinit)(void) { nullptr };
    unsigned (*retro_api_version)(void) { nullptr };
    void (*retro_get_system_info)(struct retro_system_info* info) { nullptr };
    void (*retro_get_system_av_info)(struct retro_system_av_info* info) { nullptr };
    void (*retro_set_controller_port_device)(unsigned port, unsigned device) { nullptr };
    void (*retro_reset)(void) { nullptr };
    void (*retro_run)(void) { nullptr };
    size_t (*retro_serialize_size)(void) { nullptr };
    bool (*retro_serialize)(void* data, size_t size) { nullptr };
    bool (*retro_unserialize)(const void* data, size_t size) { nullptr };
    void (*retro_cheat_reset)(void) { nullptr };
    void (*retro_cheat_set)(unsigned index, bool enabled, const char* code) { nullptr };
    bool (*retro_load_game)(const struct retro_game_info* game) { nullptr };
    void (*retro_unload_game)(void) { nullptr };
    unsigned (*retro_get_region)(void) { nullptr };
    void* (*retro_get_memory_data)(unsigned id) { nullptr };
    size_t (*retro_get_memory_size)(unsigned id) { nullptr };

    void (*retro_set_environment)(retro_environment_t) { nullptr };
    void (*retro_set_video_refresh)(retro_video_refresh_t) { nullptr };
    void (*retro_set_audio_sample)(retro_audio_sample_t) { nullptr };
    void (*retro_set_audio_sample_batch)(retro_audio_sample_batch_t) { nullptr };
    void (*retro_set_input_poll)(retro_input_poll_t) { nullptr };
    void (*retro_set_input_state)(retro_input_state_t) { nullptr };

    bool isComplete() const noexcept;
};

class CoreBackend {
public:
    virtual ~CoreBackend() = default;
    virtual const CoreApi& api() const noexcept = 0;
    virtual std::string description() const = 0;
};

class DynamicLibraryCoreBackend final : public CoreBackend {
public:
    DynamicLibraryCoreBackend(void* handle, CoreApi api, std::string path);
    ~DynamicLibraryCoreBackend() override;

    DynamicLibraryCoreBackend(const DynamicLibraryCoreBackend&) = delete;
    DynamicLibraryCoreBackend& operator=(const DynamicLibraryCoreBackend&) = delete;

    const CoreApi& api() const noexcept override;
    std::string description() const override;

    static std::unique_ptr<CoreBackend> load(const std::string& libraryPath, std::string* errorOut = nullptr);

private:
    void* handle_ { nullptr };
    CoreApi api_ {};
    std::string path_;
};

class StaticCoreBackend final : public CoreBackend {
public:
    StaticCoreBackend(CoreApi api, std::string name);
    const CoreApi& api() const noexcept override;
    std::string description() const override;

    static std::unique_ptr<CoreBackend> createStaticFceumm(std::string* errorOut = nullptr);

private:
    CoreApi api_ {};
    std::string name_;
};

} // namespace retroblast::host
