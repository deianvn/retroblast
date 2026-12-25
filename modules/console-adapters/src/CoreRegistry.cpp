#include "retroblast/adapters/CoreRegistry.hpp"
#include "retroblast/adapters/NesAdapter.hpp"
#include "retroblast/adapters/StandardConsoleAdapter.hpp"

#include <algorithm>
#include <array>
#include <cctype>

namespace retroblast::adapters {
namespace {

constexpr std::array<std::pair<ConsoleId, const char*>, 8> kConsoleKeys { {
    { ConsoleId::Nes, "nes" },
    { ConsoleId::Snes, "snes" },
    { ConsoleId::Genesis, "genesis" },
    { ConsoleId::N64, "n64" },
    { ConsoleId::PlayStation, "psx" },
    { ConsoleId::Gba, "gba" },
    { ConsoleId::GameBoy, "gb" },
    { ConsoleId::GameBoyColor, "gbc" },
} };

constexpr std::array<std::pair<ConsoleId, const char*>, 8> kConsoleNames { {
    { ConsoleId::Nes, "NES" },
    { ConsoleId::Snes, "SNES" },
    { ConsoleId::Genesis, "Sega Genesis" },
    { ConsoleId::N64, "Nintendo 64" },
    { ConsoleId::PlayStation, "PlayStation" },
    { ConsoleId::Gba, "Game Boy Advance" },
    { ConsoleId::GameBoy, "Game Boy" },
    { ConsoleId::GameBoyColor, "Game Boy Color" },
} };

constexpr std::array<std::pair<ActionId, const char*>, 33> kActionKeys { {
    { ActionId::DPadUp, "dpad_up" },
    { ActionId::DPadDown, "dpad_down" },
    { ActionId::DPadLeft, "dpad_left" },
    { ActionId::DPadRight, "dpad_right" },
    { ActionId::B, "b" },
    { ActionId::A, "a" },
    { ActionId::Select, "select" },
    { ActionId::Start, "start" },
    { ActionId::TurboB, "turbo_b" },
    { ActionId::TurboA, "turbo_a" },
    { ActionId::X, "x" },
    { ActionId::Y, "y" },
    { ActionId::L, "l" },
    { ActionId::R, "r" },
    { ActionId::L2, "l2" },
    { ActionId::R2, "r2" },
    { ActionId::Z, "z" },
    { ActionId::AnalogUp, "analog_up" },
    { ActionId::AnalogDown, "analog_down" },
    { ActionId::AnalogLeft, "analog_left" },
    { ActionId::AnalogRight, "analog_right" },
    { ActionId::CameraUp, "camera_up" },
    { ActionId::CameraDown, "camera_down" },
    { ActionId::CameraLeft, "camera_left" },
    { ActionId::CameraRight, "camera_right" },
    { ActionId::RightAnalogUp, "right_analog_up" },
    { ActionId::RightAnalogDown, "right_analog_down" },
    { ActionId::RightAnalogLeft, "right_analog_left" },
    { ActionId::RightAnalogRight, "right_analog_right" },
    { ActionId::L3, "l3" },
    { ActionId::R3, "r3" },
    { ActionId::Shift1, "shift_1" },
    { ActionId::Shift2, "shift_2" },
} };

} // namespace

const char* consoleKey(ConsoleId id) noexcept {
    for (const auto& [console, key] : kConsoleKeys) {
        if (console == id) {
            return key;
        }
    }
    return "unknown";
}

const char* consoleDisplayName(ConsoleId id) noexcept {
    for (const auto& [console, name] : kConsoleNames) {
        if (console == id) {
            return name;
        }
    }
    return "Unknown";
}

std::optional<ConsoleId> consoleFromKey(const std::string& key) noexcept {
    std::string lower = key;
    std::transform(lower.begin(), lower.end(), lower.begin(),
        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    for (const auto& [console, entry] : kConsoleKeys) {
        if (lower == entry) {
            return console;
        }
    }
    return std::nullopt;
}

const char* regionName(Region region) noexcept {
    switch (region) {
    case Region::Auto:
        return "Auto";
    case Region::Ntsc:
        return "NTSC";
    case Region::Pal:
        return "PAL";
    }
    return "Auto";
}

const char* actionKey(ActionId action) noexcept {
    for (const auto& [id, key] : kActionKeys) {
        if (id == action) {
            return key;
        }
    }
    return "unknown";
}

std::optional<ActionId> actionFromKey(const std::string& key) noexcept {
    for (const auto& [id, entry] : kActionKeys) {
        if (key == entry) {
            return id;
        }
    }
    return std::nullopt;
}

void CoreRegistry::registerAdapter(std::unique_ptr<ConsoleAdapter> adapter) {
    if (!adapter) {
        return;
    }
    const ConsoleId console = adapter->profile().id;
    adapters_[console] = std::move(adapter);
}

void CoreRegistry::registerCore(CoreDescriptor core) {
    if (core.coreId.empty()) {
        return;
    }
    cores_[core.coreId] = std::move(core);
}

const ConsoleAdapter* CoreRegistry::findAdapter(ConsoleId console) const noexcept {
    const auto it = adapters_.find(console);
    return it == adapters_.end() ? nullptr : it->second.get();
}

const ConsoleAdapter* CoreRegistry::findAdapterByExtension(std::string_view extension) const noexcept {
    for (const auto& [id, adapter] : adapters_) {
        if (adapter && adapter->supportsExtension(extension)) {
            return adapter.get();
        }
    }
    return nullptr;
}

const CoreDescriptor* CoreRegistry::findCore(const std::string& coreId) const noexcept {
    const auto it = cores_.find(coreId);
    return it == cores_.end() ? nullptr : &it->second;
}

const CoreDescriptor* CoreRegistry::defaultCoreForConsole(ConsoleId console) const noexcept {
    const auto* adapter = findAdapter(console);
    if (!adapter) {
        return nullptr;
    }
    return findCore(adapter->profile().defaultCoreId);
}

std::vector<ConsoleId> CoreRegistry::registeredConsoles() const {
    std::vector<ConsoleId> result;
    result.reserve(adapters_.size());
    for (const auto& [id, adapter] : adapters_) {
        if (adapter) {
            result.push_back(id);
        }
    }
    std::sort(result.begin(), result.end(), [](ConsoleId lhs, ConsoleId rhs) {
        return static_cast<std::uint8_t>(lhs) < static_cast<std::uint8_t>(rhs);
    });
    return result;
}

std::vector<CoreDescriptor> CoreRegistry::coresForConsole(ConsoleId console) const {
    std::vector<CoreDescriptor> result;
    for (const auto& [id, descriptor] : cores_) {
        if (descriptor.console == console) {
            result.push_back(descriptor);
        }
    }
    std::sort(result.begin(), result.end(), [](const CoreDescriptor& lhs, const CoreDescriptor& rhs) {
        return lhs.coreId < rhs.coreId;
    });
    return result;
}

CoreRegistry CoreRegistry::createDefaultPhase0(bool privateGenesisPrototype) {
    CoreRegistry registry;
    registry.registerAdapter(std::make_unique<NesAdapter>());

    CoreDescriptor fceumm;
    fceumm.coreId = "fceumm";
    fceumm.displayName = "FCEUmm";
    fceumm.console = ConsoleId::Nes;
    fceumm.license = "GPL-2.0-or-later";
    fceumm.commercialReviewRequired = true;
    fceumm.libraryBaseName = "fceumm_libretro";
    fceumm.supportsStaticLink = true;
    fceumm.ntscFps = 60.0988138974405;
    fceumm.palFps = 50.0069789081886;
    registry.registerCore(std::move(fceumm));

    for (const auto console : {ConsoleId::Snes, ConsoleId::Genesis, ConsoleId::GameBoy,
         ConsoleId::GameBoyColor, ConsoleId::Gba, ConsoleId::PlayStation, ConsoleId::N64})
        registry.registerAdapter(std::make_unique<StandardConsoleAdapter>(console, privateGenesisPrototype));
    const auto add = [&](ConsoleId console, const char* id, const char* name, const char* library, const char* license) {
        CoreDescriptor core;
        core.console = console; core.coreId = id; core.displayName = name;
        core.libraryBaseName = library; core.license = license; core.supportsStaticLink = false;
        registry.registerCore(std::move(core));
    };
    add(ConsoleId::Snes, "supafaust", "Supafaust", "mednafen_supafaust_libretro", "GPL-2.0-or-later");
    add(ConsoleId::Genesis, "ares_md", "ares Mega Drive", "ares_md_libretro", "ISC");
    if (privateGenesisPrototype)
        add(ConsoleId::Genesis, "clownmdemu", "ClownMDEmu (PRIVATE PROTOTYPE)", "clownmdemu_libretro", "AGPL-3.0-or-later");
    add(ConsoleId::GameBoy, "mgba-gb", "mGBA", "mgba_libretro", "MPL-2.0");
    add(ConsoleId::GameBoyColor, "mgba-gbc", "mGBA", "mgba_libretro", "MPL-2.0");
    add(ConsoleId::Gba, "mgba", "mGBA", "mgba_libretro", "MPL-2.0");
    add(ConsoleId::PlayStation, "mednafen_psx", "Beetle PSX", "mednafen_psx_libretro", "GPL-2.0-or-later");
    add(ConsoleId::PlayStation, "pcsx_rearmed", "PCSX-ReARMed", "pcsx_rearmed_libretro", "GPL-2.0-or-later");
    add(ConsoleId::N64, "mupen64plus_next", "Mupen64Plus-Next", "mupen64plus_next_libretro", "GPL-2.0-or-later");
    return registry;
}

} // namespace retroblast::adapters
