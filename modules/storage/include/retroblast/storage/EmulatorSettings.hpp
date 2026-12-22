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
    bool save(std::string* errorOut = nullptr) const;
    bool load(std::string* errorOut = nullptr);
private:
    std::string ps1Core_ = "auto";
    StorageLayout layout_;
    std::map<adapters::ConsoleId, int> saveLimits_;
};
} // namespace retroblast::storage
