#pragma once

#include "retroblast/storage/StorageLayout.hpp"
#include <map>

namespace retroblast::storage {

class EmulatorSettings {
public:
    static constexpr int kDefaultSaveLimit = 20;
    static constexpr int kMinSaveLimit = 1;
    static constexpr int kMaxSaveLimit = 1000;
    explicit EmulatorSettings(StorageLayout layout) : layout_(std::move(layout)) {}
    int saveLimit(adapters::ConsoleId console) const noexcept;
    void setSaveLimit(adapters::ConsoleId console, int value);
    const std::string& ps1Core() const noexcept { return ps1Core_; }
    void setPs1Core(std::string value);
    const std::string& genesisCore() const noexcept { return genesisCore_; }
    void setGenesisCore(std::string value);
    bool hideVirtualControllers() const noexcept { return hideVirtualControllers_; }
    void setHideVirtualControllers(bool hide) noexcept { hideVirtualControllers_ = hide; }
    bool save(std::string* errorOut = nullptr) const;
    bool load(std::string* errorOut = nullptr);
private:
    std::string ps1Core_ = "auto";
    std::string genesisCore_ = "auto";
    bool hideVirtualControllers_ { true };
    StorageLayout layout_;
    std::map<adapters::ConsoleId, int> saveLimits_;
};
} // namespace retroblast::storage
