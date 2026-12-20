#pragma once

#include "retroblast/host/CoreBackend.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace retroblast::host {

struct MockCheatRecord {
    unsigned index { 0 };
    bool enabled { false };
    std::string code;
};

struct MockNesState {
    bool initialized { false };
    bool gameLoaded { false };
    int initCount { 0 };
    int deinitCount { 0 };
    int loadCount { 0 };
    int unloadCount { 0 };
    int resetCount { 0 };
    int runCount { 0 };
    int cheatResetCount { 0 };
    retro_pixel_format requestedPixelFormat { RETRO_PIXEL_FORMAT_RGB565 };
    unsigned region { RETRO_REGION_NTSC };
    double fps { 60.0988138974405 };
    double sampleRate { 48000.0 };
    std::array<std::uint16_t, 4> lastPortMask {};
    std::vector<MockCheatRecord> appliedCheats;
    std::vector<std::uint8_t> loadedRom;
    std::array<std::uint8_t, 8192> batteryRam {};
    std::uint32_t frameCounter { 0 };
};

// Deterministic in-process mock NES libretro core for automated host/lifecycle tests.
class MockNesCore {
public:
    static std::unique_ptr<CoreBackend> create(MockNesState* stateOut = nullptr);
    static MockNesState& state() noexcept;
    static void resetState();
};

} // namespace retroblast::host
