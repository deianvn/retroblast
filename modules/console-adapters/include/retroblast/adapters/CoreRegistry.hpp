#pragma once

#include "retroblast/adapters/ConsoleAdapter.hpp"

#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace retroblast::adapters {

class CoreRegistry {
public:
    void registerAdapter(std::unique_ptr<ConsoleAdapter> adapter);
    void registerCore(CoreDescriptor core);

    const ConsoleAdapter* findAdapter(ConsoleId console) const noexcept;
    const ConsoleAdapter* findAdapterByExtension(std::string_view extension) const noexcept;
    const CoreDescriptor* findCore(const std::string& coreId) const noexcept;
    const CoreDescriptor* defaultCoreForConsole(ConsoleId console) const noexcept;

    std::vector<ConsoleId> registeredConsoles() const;
    std::vector<CoreDescriptor> coresForConsole(ConsoleId console) const;

    static CoreRegistry createDefaultPhase0(bool privateGenesisPrototype = false);

private:
    std::unordered_map<ConsoleId, std::unique_ptr<ConsoleAdapter>> adapters_;
    std::unordered_map<std::string, CoreDescriptor> cores_;
};

} // namespace retroblast::adapters
