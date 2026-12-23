#include "retroblast/storage/EmulatorSettings.hpp"
#include "retroblast/storage/AtomicFile.hpp"
#include <algorithm>
#include <sstream>

namespace retroblast::storage {
int EmulatorSettings::saveLimit(adapters::ConsoleId console) const noexcept {
    const auto found = saveLimits_.find(console);
    return found == saveLimits_.end() ? kDefaultSaveLimit : found->second;
}
void EmulatorSettings::setSaveLimit(adapters::ConsoleId console, int value) {
    saveLimits_[console] = std::clamp(value, kMinSaveLimit, kMaxSaveLimit);
}
void EmulatorSettings::setPs1Core(std::string value) {
    if (value == "auto" || value == "mednafen_psx" || value == "pcsx_rearmed") ps1Core_ = std::move(value);
}
void EmulatorSettings::setGenesisCore(std::string value) {
    if (value == "auto" || value == "ares_md" || value == "clownmdemu") genesisCore_ = std::move(value);
}
bool EmulatorSettings::save(std::string* errorOut) const {
    std::ostringstream out;
    out << "RBEMULATORS_V1\n" << "ps1_core " << ps1Core_ << '\n';
    out << "genesis_core " << genesisCore_ << '\n';
    out << "hide_virtual_controllers " << (hideVirtualControllers_ ? 1 : 0) << '\n';
    for (const auto& [console, count] : saveLimits_) out << adapters::consoleKey(console) << ' ' << count << '\n';
    return writeTextAtomic(layout_.profilesDir() / "emulator_settings.rbcfg", out.str(), errorOut);
}
bool EmulatorSettings::load(std::string* errorOut) {
    const auto path = layout_.profilesDir() / "emulator_settings.rbcfg";
    saveLimits_.clear();
    ps1Core_ = "auto";
    genesisCore_ = "auto";
    hideVirtualControllers_ = true;
    if (!std::filesystem::exists(path)) return true;
    std::string text;
    if (!readFileText(path, text, 1024 * 1024, errorOut)) return false;
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line != "RBEMULATORS_V1") {
        if (errorOut) *errorOut = "Unsupported emulator settings version.";
        return false;
    }
    while (std::getline(in, line)) {
        std::istringstream row(line);
        std::string key;
        int count;
        row >> key;
        if (key == "ps1_core") {
            std::string core; row >> core; setPs1Core(core);
        } else if (key == "genesis_core") {
            std::string core; row >> core; setGenesisCore(core);
        } else if (key == "hide_virtual_controllers") {
            if (!(row >> count) || (count != 0 && count != 1)) {
                if (errorOut) *errorOut = "Invalid virtual-controller visibility setting.";
                return false;
            }
            hideVirtualControllers_ = count == 1;
        } else if (row >> count) {
            if (const auto console = adapters::consoleFromKey(key)) setSaveLimit(*console, count);
        }
    }
    return true;
}
} // namespace retroblast::storage
