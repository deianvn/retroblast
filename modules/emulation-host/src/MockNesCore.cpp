#include "retroblast/host/MockNesCore.hpp"

#include <cstring>
#include <vector>

namespace retroblast::host {
namespace {

MockNesState gMockState {};
retro_environment_t gEnvCb = nullptr;
retro_video_refresh_t gVideoCb = nullptr;
retro_audio_sample_t gAudioCb = nullptr;
retro_audio_sample_batch_t gAudioBatchCb = nullptr;
retro_input_poll_t gInputPollCb = nullptr;
retro_input_state_t gInputStateCb = nullptr;
std::vector<std::uint16_t> gRgb565Frame;
std::vector<std::uint32_t> gXrgbFrame;

void mockInit(void) {
    gMockState.initialized = true;
    ++gMockState.initCount;
}

void mockDeinit(void) {
    gMockState.initialized = false;
    ++gMockState.deinitCount;
}

unsigned mockApiVersion(void) {
    return RETRO_API_VERSION;
}

void mockGetSystemInfo(struct retro_system_info* info) {
    if (!info) {
        return;
    }
    info->library_name = "MockNES";
    info->library_version = "0.1-test";
    info->valid_extensions = "nes|unf";
    info->need_fullpath = false;
    info->block_extract = false;
}

void mockGetSystemAvInfo(struct retro_system_av_info* info) {
    if (!info) {
        return;
    }
    info->geometry.base_width = 256;
    info->geometry.base_height = 240;
    info->geometry.max_width = 256;
    info->geometry.max_height = 240;
    info->geometry.aspect_ratio = 4.0f / 3.0f;
    info->timing.fps = gMockState.fps;
    info->timing.sample_rate = gMockState.sampleRate;
}

void mockSetControllerPortDevice(unsigned, unsigned) {
}

void mockReset(void) {
    ++gMockState.resetCount;
    gMockState.frameCounter = 0;
}

void mockRun(void) {
    ++gMockState.runCount;
    ++gMockState.frameCounter;

    if (gInputPollCb) {
        gInputPollCb();
    }
    if (gInputStateCb) {
        for (unsigned port = 0; port < 4; ++port) {
            gMockState.lastPortMask[port] = static_cast<std::uint16_t>(
                gInputStateCb(port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_MASK)
            );
        }
    }

    if (gVideoCb) {
        constexpr unsigned w = 256;
        constexpr unsigned h = 240;
        const std::uint8_t base = static_cast<std::uint8_t>((gMockState.frameCounter * 7) & 0xFFu);
        if (gMockState.requestedPixelFormat == RETRO_PIXEL_FORMAT_XRGB8888) {
            gXrgbFrame.resize(w * h);
            const std::uint32_t color = (static_cast<std::uint32_t>(base) << 16) |
                (static_cast<std::uint32_t>(gMockState.lastPortMask[0] & 0xFFu) << 8) | 0x40u;
            std::fill(gXrgbFrame.begin(), gXrgbFrame.end(), color);
            gVideoCb(gXrgbFrame.data(), w, h, w * sizeof(std::uint32_t));
        } else {
            gRgb565Frame.resize(w * h);
            const std::uint16_t r5 = static_cast<std::uint16_t>((base >> 3) & 0x1Fu);
            const std::uint16_t g6 = static_cast<std::uint16_t>(gMockState.lastPortMask[0] & 0x3Fu);
            const std::uint16_t b5 = 0x10u;
            const std::uint16_t px = static_cast<std::uint16_t>((r5 << 11) | (g6 << 5) | b5);
            std::fill(gRgb565Frame.begin(), gRgb565Frame.end(), px);
            gVideoCb(gRgb565Frame.data(), w, h, w * sizeof(std::uint16_t));
        }
    }

    if (gAudioBatchCb) {
        constexpr std::size_t frames = 800;
        std::int16_t samples[frames * 2];
        for (std::size_t i = 0; i < frames; ++i) {
            const std::int16_t val = static_cast<std::int16_t>(((i + gMockState.frameCounter) % 32 < 16) ? 1024 : -1024);
            samples[i * 2 + 0] = val;
            samples[i * 2 + 1] = val;
        }
        gAudioBatchCb(samples, frames);
    }
}

size_t mockSerializeSize(void) {
    return sizeof(std::uint32_t) + gMockState.batteryRam.size();
}

bool mockSerialize(void* data, size_t size) {
    if (!data || size < mockSerializeSize()) {
        return false;
    }
    auto* bytes = static_cast<std::uint8_t*>(data);
    std::memcpy(bytes, &gMockState.frameCounter, sizeof(std::uint32_t));
    std::memcpy(bytes + sizeof(std::uint32_t), gMockState.batteryRam.data(), gMockState.batteryRam.size());
    return true;
}

bool mockUnserialize(const void* data, size_t size) {
    if (!data || size < mockSerializeSize()) {
        return false;
    }
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    std::memcpy(&gMockState.frameCounter, bytes, sizeof(std::uint32_t));
    std::memcpy(gMockState.batteryRam.data(), bytes + sizeof(std::uint32_t), gMockState.batteryRam.size());
    return true;
}

void mockCheatReset(void) {
    ++gMockState.cheatResetCount;
    gMockState.appliedCheats.clear();
}

void mockCheatSet(unsigned index, bool enabled, const char* code) {
    gMockState.appliedCheats.push_back({ index, enabled, code ? code : "" });
}

bool mockLoadGame(const struct retro_game_info* game) {
    if (!game) {
        return false;
    }
    if (gEnvCb) {
        retro_pixel_format fmt = gMockState.requestedPixelFormat;
        gEnvCb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &fmt);

        retro_variable regionVar { "fceumm_region", nullptr };
        if (gEnvCb(RETRO_ENVIRONMENT_GET_VARIABLE, &regionVar) && regionVar.value) {
            if (std::strcmp(regionVar.value, "PAL") == 0) {
                gMockState.region = RETRO_REGION_PAL;
                gMockState.fps = 50.0069789081886;
            } else {
                gMockState.region = RETRO_REGION_NTSC;
                gMockState.fps = 60.0988138974405;
            }
        }
    }

    gMockState.loadedRom.clear();
    if (game->data && game->size > 0) {
        const auto* bytes = static_cast<const std::uint8_t*>(game->data);
        gMockState.loadedRom.assign(bytes, bytes + game->size);
    }
    gMockState.gameLoaded = true;
    ++gMockState.loadCount;
    return true;
}

void mockUnloadGame(void) {
    gMockState.gameLoaded = false;
    ++gMockState.unloadCount;
}

unsigned mockGetRegion(void) {
    return gMockState.region;
}

void* mockGetMemoryData(unsigned id) {
    if (id == RETRO_MEMORY_SAVE_RAM) {
        return gMockState.batteryRam.data();
    }
    return nullptr;
}

size_t mockGetMemorySize(unsigned id) {
    if (id == RETRO_MEMORY_SAVE_RAM) {
        return gMockState.batteryRam.size();
    }
    return 0;
}

void mockSetEnvironment(retro_environment_t cb) { gEnvCb = cb; }
void mockSetVideoRefresh(retro_video_refresh_t cb) { gVideoCb = cb; }
void mockSetAudioSample(retro_audio_sample_t cb) { gAudioCb = cb; }
void mockSetAudioSampleBatch(retro_audio_sample_batch_t cb) { gAudioBatchCb = cb; }
void mockSetInputPoll(retro_input_poll_t cb) { gInputPollCb = cb; }
void mockSetInputState(retro_input_state_t cb) { gInputStateCb = cb; }

} // namespace

std::unique_ptr<CoreBackend> MockNesCore::create(MockNesState* stateOut) {
    CoreApi api {};
    api.retro_init = &mockInit;
    api.retro_deinit = &mockDeinit;
    api.retro_api_version = &mockApiVersion;
    api.retro_get_system_info = &mockGetSystemInfo;
    api.retro_get_system_av_info = &mockGetSystemAvInfo;
    api.retro_set_controller_port_device = &mockSetControllerPortDevice;
    api.retro_reset = &mockReset;
    api.retro_run = &mockRun;
    api.retro_serialize_size = &mockSerializeSize;
    api.retro_serialize = &mockSerialize;
    api.retro_unserialize = &mockUnserialize;
    api.retro_cheat_reset = &mockCheatReset;
    api.retro_cheat_set = &mockCheatSet;
    api.retro_load_game = &mockLoadGame;
    api.retro_unload_game = &mockUnloadGame;
    api.retro_get_region = &mockGetRegion;
    api.retro_get_memory_data = &mockGetMemoryData;
    api.retro_get_memory_size = &mockGetMemorySize;
    api.retro_set_environment = &mockSetEnvironment;
    api.retro_set_video_refresh = &mockSetVideoRefresh;
    api.retro_set_audio_sample = &mockSetAudioSample;
    api.retro_set_audio_sample_batch = &mockSetAudioSampleBatch;
    api.retro_set_input_poll = &mockSetInputPoll;
    api.retro_set_input_state = &mockSetInputState;

    if (stateOut) {
        *stateOut = gMockState;
    }
    return std::make_unique<StaticCoreBackend>(api, "MockNES");
}

MockNesState& MockNesCore::state() noexcept {
    return gMockState;
}

void MockNesCore::resetState() {
    gMockState = MockNesState {};
}

} // namespace retroblast::host
