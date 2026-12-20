#include "retroblast/host/CoreBackend.hpp"

#include <utility>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#if defined(RETROBLAST_HAS_STATIC_FCEUMM)
extern "C" {
void retro_init(void);
void retro_deinit(void);
unsigned retro_api_version(void);
void retro_get_system_info(struct retro_system_info* info);
void retro_get_system_av_info(struct retro_system_av_info* info);
void retro_set_controller_port_device(unsigned port, unsigned device);
void retro_reset(void);
void retro_run(void);
size_t retro_serialize_size(void);
bool retro_serialize(void* data, size_t size);
bool retro_unserialize(const void* data, size_t size);
void retro_cheat_reset(void);
void retro_cheat_set(unsigned index, bool enabled, const char* code);
bool retro_load_game(const struct retro_game_info* game);
void retro_unload_game(void);
unsigned retro_get_region(void);
void* retro_get_memory_data(unsigned id);
size_t retro_get_memory_size(unsigned id);
void retro_set_environment(retro_environment_t);
void retro_set_video_refresh(retro_video_refresh_t);
void retro_set_audio_sample(retro_audio_sample_t);
void retro_set_audio_sample_batch(retro_audio_sample_batch_t);
void retro_set_input_poll(retro_input_poll_t);
void retro_set_input_state(retro_input_state_t);
}
#endif

namespace retroblast::host {
namespace {

template <typename Fn>
bool loadSymbol(void* handle, const char* name, Fn& target, std::string* errorOut) {
#if defined(_WIN32)
    auto sym = GetProcAddress(static_cast<HMODULE>(handle), name);
    if (!sym) {
        if (errorOut) {
            *errorOut = std::string("Missing libretro symbol: ") + name;
        }
        return false;
    }
    target = reinterpret_cast<Fn>(sym);
    return true;
#else
    dlerror();
    void* sym = dlsym(handle, name);
    const char* err = dlerror();
    if (err || !sym) {
        if (errorOut) {
            *errorOut = std::string("Missing libretro symbol '") + name + "': " + (err ? err : "null");
        }
        return false;
    }
    target = reinterpret_cast<Fn>(sym);
    return true;
#endif
}

} // namespace

bool CoreApi::isComplete() const noexcept {
    return retro_init && retro_deinit && retro_api_version && retro_get_system_info &&
        retro_get_system_av_info && retro_set_controller_port_device && retro_reset &&
        retro_run && retro_serialize_size && retro_serialize && retro_unserialize &&
        retro_cheat_reset && retro_cheat_set && retro_load_game && retro_unload_game &&
        retro_get_region && retro_get_memory_data && retro_get_memory_size &&
        retro_set_environment && retro_set_video_refresh && retro_set_audio_sample &&
        retro_set_audio_sample_batch && retro_set_input_poll && retro_set_input_state;
}

DynamicLibraryCoreBackend::DynamicLibraryCoreBackend(void* handle, CoreApi api, std::string path)
    : handle_(handle), api_(api), path_(std::move(path)) {
}

DynamicLibraryCoreBackend::~DynamicLibraryCoreBackend() {
    if (handle_) {
#if defined(_WIN32)
        FreeLibrary(static_cast<HMODULE>(handle_));
#else
        dlclose(handle_);
#endif
        handle_ = nullptr;
    }
}

const CoreApi& DynamicLibraryCoreBackend::api() const noexcept {
    return api_;
}

std::string DynamicLibraryCoreBackend::description() const {
    return "dynamic:" + path_;
}

std::unique_ptr<CoreBackend> DynamicLibraryCoreBackend::load(
    const std::string& libraryPath,
    std::string* errorOut
) {
    if (libraryPath.empty()) {
        if (errorOut) {
            *errorOut = "Core library path is empty.";
        }
        return nullptr;
    }

#if defined(_WIN32)
    void* handle = static_cast<void*>(LoadLibraryA(libraryPath.c_str()));
    if (!handle) {
        if (errorOut) {
            *errorOut = "Failed to load core library: " + libraryPath;
        }
        return nullptr;
    }
#else
    void* handle = dlopen(libraryPath.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        if (errorOut) {
            const char* err = dlerror();
            *errorOut = "Failed to load core library '" + libraryPath + "': " + (err ? err : "unknown error");
        }
        return nullptr;
    }
#endif

    CoreApi api {};
    const bool ok =
        loadSymbol(handle, "retro_init", api.retro_init, errorOut) &&
        loadSymbol(handle, "retro_deinit", api.retro_deinit, errorOut) &&
        loadSymbol(handle, "retro_api_version", api.retro_api_version, errorOut) &&
        loadSymbol(handle, "retro_get_system_info", api.retro_get_system_info, errorOut) &&
        loadSymbol(handle, "retro_get_system_av_info", api.retro_get_system_av_info, errorOut) &&
        loadSymbol(handle, "retro_set_controller_port_device", api.retro_set_controller_port_device, errorOut) &&
        loadSymbol(handle, "retro_reset", api.retro_reset, errorOut) &&
        loadSymbol(handle, "retro_run", api.retro_run, errorOut) &&
        loadSymbol(handle, "retro_serialize_size", api.retro_serialize_size, errorOut) &&
        loadSymbol(handle, "retro_serialize", api.retro_serialize, errorOut) &&
        loadSymbol(handle, "retro_unserialize", api.retro_unserialize, errorOut) &&
        loadSymbol(handle, "retro_cheat_reset", api.retro_cheat_reset, errorOut) &&
        loadSymbol(handle, "retro_cheat_set", api.retro_cheat_set, errorOut) &&
        loadSymbol(handle, "retro_load_game", api.retro_load_game, errorOut) &&
        loadSymbol(handle, "retro_unload_game", api.retro_unload_game, errorOut) &&
        loadSymbol(handle, "retro_get_region", api.retro_get_region, errorOut) &&
        loadSymbol(handle, "retro_get_memory_data", api.retro_get_memory_data, errorOut) &&
        loadSymbol(handle, "retro_get_memory_size", api.retro_get_memory_size, errorOut) &&
        loadSymbol(handle, "retro_set_environment", api.retro_set_environment, errorOut) &&
        loadSymbol(handle, "retro_set_video_refresh", api.retro_set_video_refresh, errorOut) &&
        loadSymbol(handle, "retro_set_audio_sample", api.retro_set_audio_sample, errorOut) &&
        loadSymbol(handle, "retro_set_audio_sample_batch", api.retro_set_audio_sample_batch, errorOut) &&
        loadSymbol(handle, "retro_set_input_poll", api.retro_set_input_poll, errorOut) &&
        loadSymbol(handle, "retro_set_input_state", api.retro_set_input_state, errorOut);

    if (!ok || !api.isComplete()) {
#if defined(_WIN32)
        FreeLibrary(static_cast<HMODULE>(handle));
#else
        dlclose(handle);
#endif
        return nullptr;
    }

    return std::make_unique<DynamicLibraryCoreBackend>(handle, api, libraryPath);
}

StaticCoreBackend::StaticCoreBackend(CoreApi api, std::string name)
    : api_(api), name_(std::move(name)) {
}

const CoreApi& StaticCoreBackend::api() const noexcept {
    return api_;
}

std::string StaticCoreBackend::description() const {
    return "static:" + name_;
}

std::unique_ptr<CoreBackend> StaticCoreBackend::createStaticFceumm(std::string* errorOut) {
#if defined(RETROBLAST_HAS_STATIC_FCEUMM)
    CoreApi api {};
    api.retro_init = &::retro_init;
    api.retro_deinit = &::retro_deinit;
    api.retro_api_version = &::retro_api_version;
    api.retro_get_system_info = &::retro_get_system_info;
    api.retro_get_system_av_info = &::retro_get_system_av_info;
    api.retro_set_controller_port_device = &::retro_set_controller_port_device;
    api.retro_reset = &::retro_reset;
    api.retro_run = &::retro_run;
    api.retro_serialize_size = &::retro_serialize_size;
    api.retro_serialize = &::retro_serialize;
    api.retro_unserialize = &::retro_unserialize;
    api.retro_cheat_reset = &::retro_cheat_reset;
    api.retro_cheat_set = &::retro_cheat_set;
    api.retro_load_game = &::retro_load_game;
    api.retro_unload_game = &::retro_unload_game;
    api.retro_get_region = &::retro_get_region;
    api.retro_get_memory_data = &::retro_get_memory_data;
    api.retro_get_memory_size = &::retro_get_memory_size;
    api.retro_set_environment = &::retro_set_environment;
    api.retro_set_video_refresh = &::retro_set_video_refresh;
    api.retro_set_audio_sample = &::retro_set_audio_sample;
    api.retro_set_audio_sample_batch = &::retro_set_audio_sample_batch;
    api.retro_set_input_poll = &::retro_set_input_poll;
    api.retro_set_input_state = &::retro_set_input_state;
    return std::make_unique<StaticCoreBackend>(api, "fceumm");
#else
    if (errorOut) {
        *errorOut = "Static FCEUmm core was not compiled into this binary.";
    }
    return nullptr;
#endif
}

} // namespace retroblast::host
