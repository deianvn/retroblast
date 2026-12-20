#pragma once

#include "retroblast/adapters/Types.hpp"
#include "retroblast/storage/StorageLayout.hpp"

#include <filesystem>
#include <string>

namespace retroblast::platform {

storage::StorageLayout resolvePlatformStorageLayout(
    const std::filesystem::path& explicitOverrideRoot = {}
);

std::filesystem::path resolveBundledCorePath(
    const adapters::CoreDescriptor& core,
    const std::filesystem::path& explicitCorePath = {}
);

const char* currentPlatformName() noexcept;

} // namespace retroblast::platform
