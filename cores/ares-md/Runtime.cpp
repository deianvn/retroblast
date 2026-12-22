#include <ares/ares.hpp>
#include <nall/thread.cpp>
#include <ares/debug/debug.cpp>
#include <ares/node/node.cpp>
#include <sys/mman.h>

// Only the allocator destructor is needed. Do not link nall's executable maps.
void nall::memory::unmap(void *address, u32 size) {
    munmap(address, size);
}

namespace ares {
Platform *platform = nullptr;
atomic<bool> _runAhead = false;
const string Name = "ares";
const string Version = "99a40a48";
const string Copyright = "ares team, Near et al";
const string License = "ISC";
const string LicenseURI = "https://opensource.org/licenses/ISC";
const string Website = "ares-emu.net";
const string WebsiteURI = "https://ares-emu.net/";
const u32 SerializerSignature = 0x31545342;
} // namespace ares
