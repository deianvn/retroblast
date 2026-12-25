#pragma once

#include "retroblast/adapters/ConsoleAdapter.hpp"
#include "retroblast/input/InputTypes.hpp"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace retroblast::input {

struct MappingProfile {
    adapters::ConsoleId console { adapters::ConsoleId::Nes };
    std::string controllerTypeKey;
    std::string individualDeviceKey; // empty = shared across all devices of this controllerTypeKey
    std::string gameId;              // empty = console default, non-empty = per-game override

    std::unordered_map<adapters::ActionId, PhysicalControl> bindings;
    std::array<std::optional<PhysicalButton>, 2> modifierButtons {};
    // Bits 0/1 require exactly Shift 1/2; modifiers themselves never reach the game.
    std::unordered_map<adapters::ActionId, std::uint8_t> bindingModifiers;
    // Analog direction bindings supplement the D-pad only after opting in.
    bool analogDpadEnabled { false };
    // Master gameplay switch for stick movement; native analog stays enabled
    // by default when loading profiles written before this setting existed.
    bool analogEnabled { true };
    AnalogCalibration calibration {};
    TurboSpeed turboSpeed { TurboSpeed::Medium };

    // A nonempty shortcut replaces the legacy Guide / Start+Select defaults.
    std::vector<PhysicalButton> menuShortcut;
    bool isMenuShortcutHeld(const DeviceLiveState& live) const noexcept;
    std::string menuShortcutLabel() const;

    // Legacy defaults retained when no custom shortcut has been configured.
    PhysicalButton pauseButton { PhysicalButton::Guide };
    bool allowStartSelectPauseChord { true };

    std::optional<PhysicalControl> bindingFor(adapters::ActionId action) const;
    std::uint8_t modifiersFor(adapters::ActionId action) const noexcept;
    std::uint8_t heldModifiers(const DeviceLiveState& live) const noexcept;
    bool isModifierButton(PhysicalButton button) const noexcept;
    bool isBindingEnabled(adapters::ActionId action, const DeviceLiveState& live, bool rawDevice = false) const noexcept;
    void setBinding(adapters::ActionId action, PhysicalControl control, std::uint8_t modifiers = 0);
    void clearBinding(adapters::ActionId action);
    bool hasAnalogDpadBindings() const noexcept;
    bool hasAnalogStickBindings(bool rightStick) const noexcept;
    std::optional<adapters::ActionId> findConflict(
        const PhysicalControl& control,
        std::optional<adapters::ActionId> ignoringAction = std::nullopt,
        std::uint8_t modifiers = 0
    ) const;

    static MappingProfile createDefaultForConsole(
        adapters::ConsoleId console,
        const std::string& controllerTypeKey = "generic_gamepad"
    );
};

// Stores and resolves profiles by console, controller type, optional individual
// device override, and optional per-game override. Player port NEVER alters resolution.
class ProfileStoreMemory {
public:
    void upsert(MappingProfile profile);
    bool remove(
        adapters::ConsoleId console,
        const std::string& controllerTypeKey,
        const std::string& individualDeviceKey = "",
        const std::string& gameId = ""
    );

    MappingProfile resolve(
        adapters::ConsoleId console,
        const DeviceIdentity& device,
        const std::string& gameId = ""
    ) const;

    // Same precedence as resolve(), without inventing an unsaved default mapping.
    const MappingProfile* findConfigured(
        adapters::ConsoleId console, const DeviceIdentity& device,
        const std::string& gameId = ""
    ) const noexcept;

    const std::vector<MappingProfile>& allProfiles() const noexcept { return profiles_; }
    void replaceAll(std::vector<MappingProfile> profiles);

private:
    const MappingProfile* findExact(
        adapters::ConsoleId console,
        const std::string& controllerTypeKey,
        const std::string& individualDeviceKey,
        const std::string& gameId
    ) const noexcept;

    std::vector<MappingProfile> profiles_;
};

} // namespace retroblast::input
