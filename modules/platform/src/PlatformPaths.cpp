#include "retroblast/platform/PlatformPaths.hpp"

#include <kit2d/core.hpp>
#if defined(__ANDROID__)
#include <kit2d/platform/android/Activity.hpp>
#endif

#include <memory>
#include <vector>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#if defined(TARGET_OS_TV) && TARGET_OS_TV
namespace retroblast::platform::tvos {
std::string persistentStorageRoot();
std::string cacheableStorageRoot();
std::string embeddedFrameworksDir();
}
#endif

namespace retroblast::platform {
namespace {

std::filesystem::path preferenceDirectory() {
    try {
        return kit2d::preferencePath("retroblast", "retroblast");
    } catch (const kit2d::Err& error) {
        kit2d::logWarning(error.what());
        return std::filesystem::current_path() / "retroblast-data";
    }
}

std::filesystem::path baseDirectory() {
    try {
        return kit2d::basePath();
    } catch (const kit2d::Err& error) {
        kit2d::logWarning(error.what());
        return std::filesystem::current_path();
    }
}

} // namespace

storage::StorageLayout resolvePlatformStorageLayout(
    const std::filesystem::path& explicitOverrideRoot
) {
    if (!explicitOverrideRoot.empty()) {
        return storage::StorageLayout::fromSingleRoot(explicitOverrideRoot);
    }

#if defined(TARGET_OS_TV) && TARGET_OS_TV
    // On tvOS, large ROM/BIOS files live in Caches (evictable by tvOS) while saves,
    // cheats, controller profiles, and metadata live in persistent storage / backup flow.
    return storage::StorageLayout::fromSplitRoots(
        std::filesystem::path { tvos::persistentStorageRoot() },
        std::filesystem::path { tvos::cacheableStorageRoot() }
    );
#elif defined(__ANDROID__)
    const char* internalPath = kit2d::android::internalStoragePath();
    const char* externalPath = kit2d::android::externalStoragePath();
    const std::filesystem::path persistent =
        (internalPath && internalPath[0] != '\0') ? std::filesystem::path { internalPath } : preferenceDirectory();
    const std::filesystem::path mediaRoot =
        (externalPath && externalPath[0] != '\0') ? std::filesystem::path { externalPath } : persistent;
    return storage::StorageLayout::fromSplitRoots(persistent, mediaRoot);
#else
    return storage::StorageLayout::fromSingleRoot(preferenceDirectory());
#endif
}

std::filesystem::path resolveBundledCorePath(
    const adapters::CoreDescriptor& core,
    const std::filesystem::path& explicitCorePath
) {
    std::error_code ec;
    if (!explicitCorePath.empty() && std::filesystem::exists(explicitCorePath, ec)) {
        return explicitCorePath;
    }

    const std::filesystem::path base = baseDirectory();
    std::vector<std::filesystem::path> candidates;

#if defined(TARGET_OS_TV) && TARGET_OS_TV
    const std::filesystem::path fwDir { tvos::embeddedFrameworksDir() };
    candidates.push_back(fwDir / (core.libraryBaseName + ".framework") / core.libraryBaseName);
#elif defined(__ANDROID__)
    candidates.push_back(std::filesystem::path("lib" + core.libraryBaseName + ".so"));
#elif defined(__APPLE__)
    candidates.push_back(base / (core.libraryBaseName + ".dylib"));
    candidates.push_back(base / "cores" / (core.libraryBaseName + ".dylib"));
    candidates.push_back(std::filesystem::current_path() / (core.libraryBaseName + ".dylib"));
#else
    candidates.push_back(base / "cores" / (core.libraryBaseName + ".so"));
    candidates.push_back(base / (core.libraryBaseName + ".so"));
    candidates.push_back(base / ("lib" + core.libraryBaseName + ".so"));
    candidates.push_back(std::filesystem::current_path() / (core.libraryBaseName + ".so"));
#endif

    for (const auto& candidate : candidates) {
        if (std::filesystem::exists(candidate, ec)) {
            return candidate;
        }
    }
    return candidates.empty() ? std::filesystem::path {} : candidates.front();
}

const char* currentPlatformName() noexcept {
#if defined(TARGET_OS_TV) && TARGET_OS_TV
    return "tvOS";
#elif defined(__ANDROID__)
    return "Android TV";
#elif defined(__APPLE__)
    return "macOS (Desktop Dev Harness)";
#else
    return "Desktop";
#endif
}

} // namespace retroblast::platform
