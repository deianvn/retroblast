#pragma once
#include <kitfs/FileSystem.hpp>
#include <libretro.h>
#include <optional>

namespace retroblast::host {
// Libretro has a single active core. Its VFS callbacks use this bridge for local
// saves/BIOS and seekable KitFS streams for disc images and their companion files.
class CoreFileSystem {
public:
    explicit CoreFileSystem(kitfs::FileSystem* fileSystem);
    ~CoreFileSystem();
    retro_vfs_interface* interface() noexcept;
    std::string mount(const kitfs::Resource& resource);
    static std::optional<kitfs::Resource> resolve(const char* path);
private:
    kitfs::FileSystem* fileSystem_;
    kitfs::Uri root_;
    static CoreFileSystem* active_;
};
}
