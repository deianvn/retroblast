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
bool EmulatorSettings::save(std::string* errorOut) const {
    std::ostringstream out;
    out << "RBEMULATORS_V1\n";
    for (const auto& [console, count] : saveLimits_) out << adapters::consoleKey(console) << ' ' << count << '\n';
    return writeTextAtomic(layout_.profilesDir() / "emulator_settings.rbcfg", out.str(), errorOut);
}
bool EmulatorSettings::load(std::string* errorOut) {
    const auto path = layout_.profilesDir() / "emulator_settings.rbcfg";
    saveLimits_.clear();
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
        if (row >> key >> count) {
            if (const auto console = adapters::consoleFromKey(key)) setSaveLimit(*console, count);
        }
    }
    return true;
}
} // namespace retroblast::storage
