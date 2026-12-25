#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace retroblast::adapters {

enum class ConsoleId : std::uint8_t {
    Nes = 0,
    Snes,
    Genesis,
    N64,
    PlayStation,
    Gba,
    GameBoy,
    GameBoyColor,
};

enum class Region : std::uint8_t {
    Auto = 0,
    Ntsc,
    Pal,
};

enum class ActionId : std::uint16_t {
    DPadUp = 0,
    DPadDown,
    DPadLeft,
    DPadRight,
    B,
    A,
    Select,
    Start,
    TurboB,
    TurboA,
    // Extended actions for Phase 2/3 consoles
    X,
    Y,
    L,
    R,
    L2,
    R2,
    Z,
    AnalogUp,
    AnalogDown,
    AnalogLeft,
    AnalogRight,
    // N64 C-buttons modeled as four semantic camera directions (never C1-C4)
    CameraUp,
    CameraDown,
    CameraLeft,
    CameraRight,
    RightAnalogUp,
    RightAnalogDown,
    RightAnalogLeft,
    RightAnalogRight,
    L3,
    R3,
    Shift1, // Frontend modifier configuration only; never sent to a core.
    Shift2,
};

struct ActionDescriptor {
    ActionId id { ActionId::A };
    std::string key;
    std::string displayName;
    bool required { true };
    bool isTurbo { false };
    std::optional<ActionId> turboTarget;
    bool isAnalog { false };
    int retroPadId { -1 };
};

enum class CheatFormat : std::uint8_t {
    NesGameGenie = 0,
    NesProActionReplay,
    RawHex,
};

struct CheatKeyboardSpec {
    std::string formatName;
    std::string allowedCharacters;
    std::vector<std::size_t> validLengths;
    bool uppercaseOnly { true };
};

struct CheatCodeValidation {
    bool valid { false };
    std::string normalizedCode;
    std::string errorMessage;
};

struct DecodedGameGenieCode {
    std::uint16_t address { 0 };
    std::uint8_t value { 0 };
    std::optional<std::uint8_t> compare;
};

struct CheatGroup {
    std::string id;
    std::string name;
    bool enabled { false };
    CheatFormat format { CheatFormat::NesGameGenie };
    std::vector<std::string> codes;
};

struct CoreCheatCommand {
    unsigned index { 0 };
    std::string groupId;
    bool enabled { true };
    std::string coreCode;
};

struct CoreOption {
    std::string key;
    std::string value;
};

struct CoreDescriptor {
    std::string coreId;
    std::string displayName;
    ConsoleId console { ConsoleId::Nes };
    std::string license;
    bool commercialReviewRequired { true };
    std::string libraryBaseName;
    bool supportsStaticLink { true };
    double ntscFps { 60.0988138974405 };
    double palFps { 50.0069789081886 };
};

struct ConsoleProfile {
    ConsoleId id { ConsoleId::Nes };
    std::string key;
    std::string displayName;
    std::string defaultCoreId;
    std::uint8_t standardPorts { 2 };
    std::uint8_t maxPorts { 4 };
    std::vector<std::string> supportedExtensions;
    std::vector<CheatFormat> supportedCheatFormats;
    bool supportsTvRemote { false };
    unsigned analogStickCount {1}; // Optional D-pad stick for digital consoles; native sticks otherwise.
    unsigned libretroControllerDevice { 1 }; // Standard RetroPad, or a core-specific subclass.
};

const char* consoleKey(ConsoleId id) noexcept;
const char* consoleDisplayName(ConsoleId id) noexcept;
std::optional<ConsoleId> consoleFromKey(const std::string& key) noexcept;
const char* regionName(Region region) noexcept;
const char* actionKey(ActionId action) noexcept;
std::optional<ActionId> actionFromKey(const std::string& key) noexcept;

} // namespace retroblast::adapters
