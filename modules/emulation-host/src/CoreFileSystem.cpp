#include "retroblast/host/CoreFileSystem.hpp"
#include <algorithm>
#include <cstdio>
#include <array>
#include <cstring>
#include <limits>
#ifdef _WIN32
#include <io.h>
#define fseeko _fseeki64
#define ftello _ftelli64
#else
#include <unistd.h>
#endif

struct retro_vfs_file_handle {
    std::string path;
    FILE* local = nullptr;
    std::unique_ptr<kitfs::InputStream> remote;
    std::array<unsigned char, 128 * 1024> buffer {};
    uint64_t position = 0;
    uint64_t bufferStart = 0;
    std::size_t buffered = 0;
    ~retro_vfs_file_handle() { if (local) std::fclose(local); }
};
struct retro_vfs_dir_handle {
    std::vector<std::pair<std::string, bool>> entries;
    std::size_t next = 0;
    std::size_t current = 0;
};

namespace retroblast::host {
CoreFileSystem* CoreFileSystem::active_ = nullptr;
namespace {
constexpr std::string_view prefix = "/__retroblast_vfs__";
bool virtualPath(const char* path) {
    return path && (std::string_view(path).find("://") != std::string_view::npos ||
        std::string_view(path).starts_with(std::string(prefix) + "/") || path == prefix);
}
const char* pathOf(retro_vfs_file_handle* f) { return f ? f->path.c_str() : nullptr; }
retro_vfs_file_handle* open(const char* path, unsigned mode, unsigned) {
    if (!path) return nullptr;
    auto handle = std::make_unique<retro_vfs_file_handle>();
    handle->path = path;
    if (virtualPath(path)) {
        if (mode != RETRO_VFS_FILE_ACCESS_READ) return nullptr;
        auto resource = CoreFileSystem::resolve(path);
        if (!resource) return nullptr;
        auto stream = resource->openRead();
        if (!stream || !(*stream)->canSeek() || !(*stream)->size() || *(*stream)->size() > INT64_MAX) return nullptr;
        handle->remote = std::move(*stream);
    } else {
        const bool write = mode & RETRO_VFS_FILE_ACCESS_WRITE;
        const bool read = mode & RETRO_VFS_FILE_ACCESS_READ;
        const bool update = mode & RETRO_VFS_FILE_ACCESS_UPDATE_EXISTING;
        handle->local = std::fopen(path, write ? (update ? "r+b" : (read ? "w+b" : "wb")) : "rb");
        if (!handle->local) return nullptr;
    }
    return handle.release();
}
int close(retro_vfs_file_handle* f) {
    if (!f) return -1;
    int status = 0;
    if (f->local) { status = std::fclose(f->local); f->local = nullptr; }
    delete f;
    return status;
}
int64_t tell(retro_vfs_file_handle* f) { return !f ? -1 : f->local ? ftello(f->local) : static_cast<int64_t>(f->position); }
int64_t size(retro_vfs_file_handle* f) {
    if (!f) return -1;
    if (f->remote) return static_cast<int64_t>(*f->remote->size());
    const auto position = ftello(f->local);
    if (position < 0 || fseeko(f->local, 0, SEEK_END)) return -1;
    const auto length = ftello(f->local);
    if (fseeko(f->local, position, SEEK_SET)) return -1;
    return length;
}
int64_t seek(retro_vfs_file_handle* f, int64_t offset, int origin) {
    if (!f || origin < 0 || origin > 2) return -1;
    if (f->local) return fseeko(f->local, offset, origin == 0 ? SEEK_SET : origin == 1 ? SEEK_CUR : SEEK_END) ? -1 : tell(f);
    const int64_t base = origin == 0 ? 0 : origin == 1 ? tell(f) : size(f);
    if (base < 0 || (offset >= 0 ? offset > INT64_MAX - base : offset < -base)) return -1;
    // Keep a logical cursor: seeking within read-ahead must not move the
    // underlying stream and discard useful sectors.
    f->position = static_cast<uint64_t>(base + offset);
    return static_cast<int64_t>(f->position);
}
int64_t read(retro_vfs_file_handle* f, void* data, uint64_t count) {
    if (!f || (count && !data) || count > std::numeric_limits<std::size_t>::max() || count > INT64_MAX) return -1;
    if (f->local) {
        const auto n = std::fread(data, 1, static_cast<std::size_t>(count), f->local);
        return std::ferror(f->local) ? -1 : static_cast<int64_t>(n);
    }
    if (count && !data) return -1;
    uint64_t done = 0;
    const auto length = static_cast<uint64_t>(size(f));
    while (done < count && f->position < length) {
        if (f->position < f->bufferStart || f->position - f->bufferStart >= f->buffered) {
            auto result = f->remote->seek(f->position);
            if (!result || *result != f->position) return done ? static_cast<int64_t>(done) : -1;
            f->bufferStart = f->position;
            f->buffered = 0;
            const auto wanted = static_cast<std::size_t>(std::min<uint64_t>(f->buffer.size(), length - f->position));
            // Network streams may legally return short reads before EOF.
            while (f->buffered < wanted) {
                auto n = f->remote->read(f->buffer.data() + f->buffered, wanted - f->buffered);
                if (!n) {
                    if (!f->buffered) return done ? static_cast<int64_t>(done) : -1;
                    break; // Deliver bytes already received; retry on the next fill.
                }
                if (*n == 0) break;
                f->buffered += *n;
            }
            if (!f->buffered) break;
        }
        const auto offset = static_cast<std::size_t>(f->position - f->bufferStart);
        const auto n = static_cast<std::size_t>(std::min<uint64_t>(count - done, f->buffered - offset));
        std::memcpy(static_cast<unsigned char*>(data) + done, f->buffer.data() + offset, n);
        f->position += n;
        done += n;
    }
    return static_cast<int64_t>(done);
}
int64_t write(retro_vfs_file_handle* f, const void* data, uint64_t count) {
    if (!f || !f->local || count > std::numeric_limits<std::size_t>::max() || count > INT64_MAX) return -1;
    const auto n = std::fwrite(data, 1, static_cast<std::size_t>(count), f->local);
    return std::ferror(f->local) ? -1 : static_cast<int64_t>(n);
}
int flush(retro_vfs_file_handle* f) { return !f ? -1 : f->local ? std::fflush(f->local) : 0; }
int remove(const char* path) { return !path || virtualPath(path) ? -1 : std::remove(path); }
int rename(const char* from, const char* to) { return !from || !to || virtualPath(from) || virtualPath(to) ? -1 : std::rename(from, to); }
int64_t truncate(retro_vfs_file_handle* f, int64_t length) {
    if (!f || !f->local || length < 0 || std::fflush(f->local)) return -1;
#ifdef _WIN32
    return _chsize_s(_fileno(f->local), length) ? -1 : length;
#else
    return ftruncate(fileno(f->local), length) ? -1 : length;
#endif
}
int stat64(const char* path, int64_t* length) {
    if (length) *length = 0;
    if (!path) return 0;
    if (virtualPath(path)) {
        auto resource = CoreFileSystem::resolve(path);
        if (!resource) return 0;
        auto entry = resource->stat();
        if (!entry || entry->size > INT64_MAX) return 0;
        if (length) *length = static_cast<int64_t>(entry->size);
        return RETRO_VFS_STAT_IS_VALID | (entry->isDirectory() ? RETRO_VFS_STAT_IS_DIRECTORY : 0);
    }
    std::error_code ec;
    const auto info = std::filesystem::status(path, ec);
    if (ec || !std::filesystem::exists(info)) return 0;
    if (std::filesystem::is_regular_file(info)) {
        const auto bytes = std::filesystem::file_size(path, ec);
        if (ec || bytes > INT64_MAX) return 0;
        if (length) *length = static_cast<int64_t>(bytes);
    }
    return RETRO_VFS_STAT_IS_VALID | (std::filesystem::is_directory(info) ? RETRO_VFS_STAT_IS_DIRECTORY : 0);
}
int stat32(const char* path, int32_t* length) {
    int64_t bytes = 0;
    const int result = stat64(path, &bytes);
    if (length) *length = static_cast<int32_t>(std::min<int64_t>(bytes, INT32_MAX));
    return result;
}
int mkdir(const char* path) {
    if (!path || virtualPath(path)) return -1;
    std::error_code ec;
    if (std::filesystem::create_directory(path, ec)) return 0;
    return !ec && std::filesystem::is_directory(path, ec) ? -2 : -1;
}
retro_vfs_dir_handle* opendir(const char* path, bool hidden) {
    if (!path) return nullptr;
    auto dir = std::make_unique<retro_vfs_dir_handle>();
    if (virtualPath(path)) {
        auto resource = CoreFileSystem::resolve(path);
        if (!resource) return nullptr;
        auto entries = resource->list();
        if (!entries) return nullptr;
        for (const auto& entry : *entries)
            if (hidden || !entry.name.starts_with('.')) dir->entries.emplace_back(entry.name, entry.isDirectory());
    } else {
        std::error_code ec;
        std::filesystem::directory_iterator it(path, ec), end;
        if (ec) return nullptr;
        for (; it != end; it.increment(ec)) {
            if (ec) return nullptr;
            const auto name = it->path().filename().string();
            if (hidden || !name.starts_with('.')) dir->entries.emplace_back(name, it->is_directory(ec));
        }
        if (ec) return nullptr;
    }
    return dir.release();
}
bool readdir(retro_vfs_dir_handle* d) { if (!d || d->next >= d->entries.size()) return false; d->current = d->next++; return true; }
const char* dirName(retro_vfs_dir_handle* d) { return d && d->next ? d->entries[d->current].first.c_str() : nullptr; }
bool dirIsDir(retro_vfs_dir_handle* d) { return d && d->next && d->entries[d->current].second; }
int closedir(retro_vfs_dir_handle* d) { if (!d) return -1; delete d; return 0; }
retro_vfs_interface vfs {pathOf, open, close, size, tell, seek, read, write, flush,
    remove, rename, truncate, stat32, mkdir, opendir, readdir, dirName, dirIsDir, closedir, stat64};
}
CoreFileSystem::CoreFileSystem(kitfs::FileSystem* fs) : fileSystem_(fs) { active_ = this; }
CoreFileSystem::~CoreFileSystem() { if (active_ == this) active_ = nullptr; }
retro_vfs_interface* CoreFileSystem::interface() noexcept { return &vfs; }
std::string CoreFileSystem::mount(const kitfs::Resource& resource) {
    root_ = resource.uri().withPath("/");
    return resource.uriString();
}
std::optional<kitfs::Resource> CoreFileSystem::resolve(const char* path) {
    if (!virtualPath(path) || !active_ || !active_->fileSystem_) return {};
    const std::string_view value(path);
    if (value.find("://") != std::string_view::npos) {
        // Core path helpers can append decoded companion filenames to an
        // encoded URI. Uri::parse normalizes dot segments and decodes once.
        auto uri = kitfs::Uri::parse(value);
        if (!uri) return {};
        return active_->fileSystem_->resource(*uri);
    }
    if (!active_->root_.isValid()) return {};
    return active_->fileSystem_->resource(active_->root_.withPath(value.substr(prefix.size())));
}
}
