#import <Foundation/Foundation.h>

#include <string>

namespace retroblast::platform::tvos {

namespace {

std::string resolveSearchPath(NSSearchPathDirectory directory) {
    @autoreleasepool {
        NSFileManager* fm = [NSFileManager defaultManager];
        NSURL* url = [[fm URLsForDirectory:directory inDomains:NSUserDomainMask] firstObject];
        if (!url) {
            return {};
        }
        NSURL* appUrl = [url URLByAppendingPathComponent:@"RetroBlast" isDirectory:YES];
        [fm createDirectoryAtURL:appUrl withIntermediateDirectories:YES attributes:nil error:nil];
        return std::string { appUrl.path.UTF8String };
    }
}

} // namespace

// On tvOS, local app storage is strictly capped and Caches can be purged by the OS
// at any time. Keep small high-value files (battery saves, cheats, controller profiles,
// metadata) separated from large evictable ROM/BIOS caches, and pair with explicit
// backup/export + missing-file recovery.
std::string persistentStorageRoot() {
    std::string path = resolveSearchPath(NSApplicationSupportDirectory);
    if (!path.empty()) {
        return path;
    }
    return resolveSearchPath(NSCachesDirectory);
}

std::string cacheableStorageRoot() {
    return resolveSearchPath(NSCachesDirectory);
}

std::string embeddedFrameworksDir() {
    @autoreleasepool {
        NSString* path = NSBundle.mainBundle.privateFrameworksPath;
        return path ? std::string { path.UTF8String } : std::string {};
    }
}

} // namespace retroblast::platform::tvos
