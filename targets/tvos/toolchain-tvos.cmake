# Native Apple TV (tvOS) CMake toolchain for RetroBlast.
# Targets Apple TV 4K (arm64) exclusively; phone/tablet iOS builds are rejected.

set(CMAKE_SYSTEM_NAME tvOS)
set(CMAKE_OSX_SYSROOT appletvos CACHE STRING "Apple TVOS SDK" FORCE)
set(CMAKE_OSX_ARCHITECTURES arm64 CACHE STRING "tvOS architecture" FORCE)
set(CMAKE_OSX_DEPLOYMENT_TARGET "16.0" CACHE STRING "Minimum tvOS version" FORCE)

set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# Default to static core linkage for Phase 0; set RETROBLAST_TVOS_EMBEDDED_FRAMEWORKS=ON
# when testing multi-core embedded signed .framework bundles.
if(NOT DEFINED RETROBLAST_TVOS_EMBEDDED_FRAMEWORKS)
    set(RETROBLAST_STATIC_CORES ON CACHE BOOL "" FORCE)
endif()
set(RETROBLAST_USE_BUNDLED_SDL3 ON CACHE BOOL "" FORCE)
set(RETROBLAST_BUILD_TESTS OFF CACHE BOOL "" FORCE)
