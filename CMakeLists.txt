cmake_minimum_required(VERSION 3.24)
project(retroblast VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

# Enforce TV-only mobile platform boundaries: phone/tablet iOS builds are explicitly excluded.
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    message(FATAL_ERROR
        "RetroBlast targets TV platforms only (Android TV / Google TV and Apple TV tvOS). "
        "iPhone/iPad (iOS) targets are explicitly excluded.")
endif()

option(RETROBLAST_BUILD_FCEUMM "Build bundled libretro-fceumm NES core" ON)
option(RETROBLAST_BUILD_TESTS "Build RetroBlast unit and integration tests" ON)
option(RETROBLAST_USE_BUNDLED_SDL3 "Fetch and build SDL3 3.2.12 via FetchContent" OFF)
option(RETROBLAST_TVOS_EMBEDDED_FRAMEWORKS "Package libretro cores as embedded frameworks on tvOS" OFF)

if(CMAKE_SYSTEM_NAME STREQUAL "tvOS" AND NOT RETROBLAST_TVOS_EMBEDDED_FRAMEWORKS)
    option(RETROBLAST_STATIC_CORES "Link bundled libretro cores statically" ON)
else()
    option(RETROBLAST_STATIC_CORES "Link bundled libretro cores statically" OFF)
endif()

if(CMAKE_CROSSCOMPILING OR ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "tvOS")
    set(RETROBLAST_BUILD_TESTS OFF CACHE BOOL "Build RetroBlast tests" FORCE)
endif()

if(ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "tvOS")
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
    enable_language(OBJCXX)
endif()

# -----------------------------------------------------------------------------
# Third-party: SDL3
# -----------------------------------------------------------------------------
if(NOT TARGET SDL3::SDL3)
    if(NOT RETROBLAST_USE_BUNDLED_SDL3)
        find_package(SDL3 3.2.12 CONFIG QUIET)
    endif()

    if(NOT TARGET SDL3::SDL3)
        include(FetchContent)
        if(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
            set(SDL_SHARED OFF CACHE BOOL "" FORCE)
            set(SDL_STATIC ON CACHE BOOL "" FORCE)
        else()
            set(SDL_SHARED ON CACHE BOOL "" FORCE)
            set(SDL_STATIC OFF CACHE BOOL "" FORCE)
        endif()
        set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
        set(SDL_TESTS OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(
            SDL3
            URL https://github.com/libsdl-org/SDL/releases/download/release-3.2.12/SDL3-3.2.12.tar.gz
            URL_HASH SHA256=9734f308e130c64a2b4df6bca5884c5aca577ee6c7c77ab3379474ea85e51f96
        )
        FetchContent_MakeAvailable(SDL3)
    endif()
endif()

# -----------------------------------------------------------------------------
# Third-party: kit2d (v0.7) with external backend
# Emulator timing and SDL3 streaming video/audio/gamepad discovery stay owned
# by RetroBlast; kit2d provides portable UI scene/sprite/viewport primitives.
# -----------------------------------------------------------------------------
set(KIT2D_BACKEND "external" CACHE STRING "Use RetroBlast SDL3 external backend for kit2d" FORCE)
set(KIT2D_ASYNC_ASSETS OFF CACHE BOOL "Disable kit2d async asset worker threads" FORCE)
set(KIT2D_BUILD_EXAMPLE OFF CACHE BOOL "Disable kit2d Bricks example" FORCE)
set(KIT2D_BUILD_ATLAS OFF CACHE BOOL "Disable kit2d atlas CLI" FORCE)
set(KIT2D_BUILD_COLLISION_EDITOR OFF CACHE BOOL "Disable kit2d collision editor" FORCE)

set(_retroblast_saved_build_testing "${BUILD_TESTING}")
set(BUILD_TESTING OFF CACHE BOOL "Temporarily disable subproject tests" FORCE)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../kit2d/CMakeLists.txt")
    if(ANDROID)
        set(KIT2D_BUILD_TEXT ON CACHE BOOL "Use smooth KitFS browser fonts" FORCE)
    else()
        find_package(SDL3_ttf 3.2 CONFIG QUIET)
    endif()
    if(TARGET SDL3_ttf::SDL3_ttf)
        set(KIT2D_BUILD_TEXT ON CACHE BOOL "Use smooth KitFS browser fonts" FORCE)
    endif()
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../kit2d" kit2d-build EXCLUDE_FROM_ALL)
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/kit2d/CMakeLists.txt")
    add_subdirectory(third_party/kit2d EXCLUDE_FROM_ALL)
else()
    include(FetchContent)
    FetchContent_Declare(
        kit2d
        GIT_REPOSITORY https://github.com/deianvn/kit2d.git
        GIT_TAG v0.7
    )
    FetchContent_MakeAvailable(kit2d)
endif()

set(BUILD_TESTING "${_retroblast_saved_build_testing}" CACHE BOOL "Restore BUILD_TESTING" FORCE)

# -----------------------------------------------------------------------------
# Third-party: KitFS (protocol-agnostic VFS + kit2d TV-first file browser UI)
# Automatically reuses Kit2D::scene defined above without duplicating kit2d/SDL3.
# -----------------------------------------------------------------------------
set(RETROBLAST_KITFS_SOURCE_DIR "" CACHE PATH "Optional path to local KitFS checkout")
if(RETROBLAST_KITFS_SOURCE_DIR AND EXISTS "${RETROBLAST_KITFS_SOURCE_DIR}/CMakeLists.txt")
    set(_retroblast_kitfs_dir "${RETROBLAST_KITFS_SOURCE_DIR}")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/kitfs/CMakeLists.txt")
    set(_retroblast_kitfs_dir "${CMAKE_CURRENT_SOURCE_DIR}/third_party/kitfs")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../kitfs/CMakeLists.txt")
    set(_retroblast_kitfs_dir "${CMAKE_CURRENT_SOURCE_DIR}/../kitfs")
else()
    message(FATAL_ERROR
        "KitFS not found. Place kitfs in third_party/kitfs or ../kitfs, "
        "or pass -DRETROBLAST_KITFS_SOURCE_DIR=<path>.")
endif()

option(RETROBLAST_FETCH_LIBSMB2 "Fetch libsmb2 via FetchContent for full SMB2/SMB3 browsing when not installed" ON)
set(KITFS_BUILD_UI ON CACHE BOOL "Build KitFS kit2d UI library" FORCE)
set(KITFS_BUILD_DEMO OFF CACHE BOOL "Disable KitFS standalone demo" FORCE)
set(KITFS_BUILD_TESTS OFF CACHE BOOL "Disable KitFS standalone tests" FORCE)
set(KITFS_ENABLE_LIBSMB2 ON CACHE BOOL "Enable SMB2/SMB3 support in KitFS" FORCE)
set(KITFS_FETCH_LIBSMB2 ${RETROBLAST_FETCH_LIBSMB2} CACHE BOOL "Fetch libsmb2 in KitFS when not installed" FORCE)
add_subdirectory("${_retroblast_kitfs_dir}" "${CMAKE_CURRENT_BINARY_DIR}/kitfs-build" EXCLUDE_FROM_ALL)

# -----------------------------------------------------------------------------
# Third-party: libretro headers & bundled FCEUmm NES core
# -----------------------------------------------------------------------------
add_library(libretro_headers INTERFACE)
target_include_directories(libretro_headers INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libretro-fceumm/src/drivers/libretro/libretro-common/include"
)

if(RETROBLAST_BUILD_FCEUMM)
    include(cmake/BuildFceumm.cmake)
    retroblast_add_fceumm_core()
endif()

# -----------------------------------------------------------------------------
# Shared warning helper
# -----------------------------------------------------------------------------
function(retroblast_enable_warnings target)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    elseif(MSVC)
        target_compile_options(${target} PRIVATE /W4)
    endif()
endfunction()

find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)

# -----------------------------------------------------------------------------
# Module 1: console-adapters
# -----------------------------------------------------------------------------
add_library(retroblast_console_adapters STATIC
    modules/console-adapters/src/CoreRegistry.cpp
    modules/console-adapters/src/NesAdapter.cpp
    modules/console-adapters/src/StandardConsoleAdapter.cpp
)
target_include_directories(retroblast_console_adapters PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/modules/console-adapters/include"
)
target_link_libraries(retroblast_console_adapters PUBLIC libretro_headers)
retroblast_enable_warnings(retroblast_console_adapters)

# -----------------------------------------------------------------------------
# Module 2: input
# -----------------------------------------------------------------------------
add_library(retroblast_input STATIC
    modules/input/src/DeviceRegistry.cpp
    modules/input/src/MappingProfile.cpp
    modules/input/src/MappingWizard.cpp
    modules/input/src/PortAssigner.cpp
    modules/input/src/TurboScheduler.cpp
    modules/input/src/InputRouter.cpp
)
target_include_directories(retroblast_input PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/modules/input/include"
)
target_link_libraries(retroblast_input PUBLIC retroblast_console_adapters)
retroblast_enable_warnings(retroblast_input)

# -----------------------------------------------------------------------------
# Module 3: storage
# -----------------------------------------------------------------------------
add_library(retroblast_storage STATIC
    modules/storage/src/StorageLayout.cpp
    modules/storage/src/AtomicFile.cpp
    modules/storage/src/RomIdentity.cpp
    modules/storage/src/RomContent.cpp
    modules/storage/src/CheatStore.cpp
    modules/storage/src/ProfileStore.cpp
    modules/storage/src/SaveManager.cpp
    modules/storage/src/EmulatorSettings.cpp
    modules/storage/src/CoreStorageConfig.cpp
    modules/storage/src/LibraryIndex.cpp
)
target_include_directories(retroblast_storage PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/modules/storage/include"
)
target_link_libraries(retroblast_storage PUBLIC
    KitFS::kitfs
    ZLIB::ZLIB
    retroblast_console_adapters
    retroblast_input
)
retroblast_enable_warnings(retroblast_storage)

# -----------------------------------------------------------------------------
# Module 4: emulation-host
# -----------------------------------------------------------------------------
add_library(retroblast_emulation_host STATIC
    modules/emulation-host/src/CoreFileSystem.cpp
    modules/emulation-host/src/CoreBackend.cpp
    modules/emulation-host/src/AudioRingBuffer.cpp
    modules/emulation-host/src/LibretroHost.cpp
    modules/emulation-host/src/MockNesCore.cpp
)
target_include_directories(retroblast_emulation_host PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/modules/emulation-host/include"
)
target_link_libraries(retroblast_emulation_host PUBLIC
    KitFS::kitfs
    libretro_headers
    retroblast_console_adapters
    retroblast_input
    Threads::Threads
    ${CMAKE_DL_LIBS}
)
if(RETROBLAST_BUILD_FCEUMM AND RETROBLAST_STATIC_CORES)
    target_link_libraries(retroblast_emulation_host PUBLIC fceumm_libretro)
    target_compile_definitions(retroblast_emulation_host PUBLIC RETROBLAST_HAS_STATIC_FCEUMM=1)
endif()
retroblast_enable_warnings(retroblast_emulation_host)

# -----------------------------------------------------------------------------
# Module 5: platform (SDL3 + kit2d external backend + Android TV / tvOS paths)
# -----------------------------------------------------------------------------
add_library(retroblast_platform STATIC
    modules/platform/src/PlatformPaths.cpp
    modules/platform/src/Kit2dSdlBackend.cpp
    modules/platform/src/TvPlatform.cpp
)
if(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
    target_sources(retroblast_platform PRIVATE targets/tvos/TvOsStorageBridge.mm)
    set_source_files_properties(targets/tvos/TvOsStorageBridge.mm PROPERTIES
        COMPILE_FLAGS "-fobjc-arc"
    )
    find_library(TVOS_FOUNDATION Foundation REQUIRED)
    find_library(TVOS_UIKIT UIKit REQUIRED)
    find_library(TVOS_GAMECONTROLLER GameController REQUIRED)
    find_library(TVOS_METAL Metal REQUIRED)
    target_link_libraries(retroblast_platform PUBLIC
        "${TVOS_FOUNDATION}"
        "${TVOS_UIKIT}"
        "${TVOS_GAMECONTROLLER}"
        "${TVOS_METAL}"
    )
endif()
target_include_directories(retroblast_platform PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/modules/platform/include"
)
target_link_libraries(retroblast_platform PUBLIC
    Kit2D::scene
    SDL3::SDL3
    retroblast_input
    retroblast_storage
    retroblast_emulation_host
)
retroblast_enable_warnings(retroblast_platform)

# -----------------------------------------------------------------------------
# Module 6: frontend-tv
# -----------------------------------------------------------------------------
add_library(retroblast_frontend_tv STATIC
    modules/frontend-tv/src/FocusGraph.cpp
    modules/frontend-tv/src/BitmapFont.cpp
    modules/frontend-tv/src/ControllerDiagram.cpp
    modules/frontend-tv/src/ControllerConfiguration.cpp
    modules/frontend-tv/src/GameGenieKeyboard.cpp
    modules/frontend-tv/src/TvFrontendApp.cpp
    modules/frontend-tv/src/ConsoleMenus.cpp
    modules/frontend-tv/src/SaveHistoryMenu.cpp
    modules/frontend-tv/src/PauseMenu.cpp
    modules/frontend-tv/src/NavigationSetup.cpp
)
target_include_directories(retroblast_frontend_tv PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/modules/frontend-tv/include"
)
target_link_libraries(retroblast_frontend_tv PUBLIC
    Kit2D::scene
    KitFS::ui
    retroblast_platform
    retroblast_emulation_host
    retroblast_input
    retroblast_storage
    retroblast_console_adapters
)
retroblast_enable_warnings(retroblast_frontend_tv)

# -----------------------------------------------------------------------------
# Application target (Android TV shared lib, tvOS app bundle, or desktop harness)
# -----------------------------------------------------------------------------
if(ANDROID)
    add_library(retroblast SHARED app/main.cpp)
    set_target_properties(retroblast PROPERTIES OUTPUT_NAME "main")
elseif(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
    add_executable(retroblast MACOSX_BUNDLE app/main.cpp)
    set_target_properties(retroblast PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/targets/tvos/Info.plist.in"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.retroblast.tv"
        MACOSX_BUNDLE_BUNDLE_NAME "RetroBlast"
    )
else()
    add_executable(retroblast app/main.cpp)
endif()

target_link_libraries(retroblast PRIVATE retroblast_frontend_tv SDL3::SDL3)
if(RETROBLAST_BUILD_FCEUMM AND NOT RETROBLAST_STATIC_CORES)
    add_dependencies(retroblast fceumm_libretro)
    target_compile_definitions(retroblast PRIVATE
        RETROBLAST_DEFAULT_NES_CORE_PATH="$<TARGET_FILE:fceumm_libretro>"
    )
endif()
retroblast_enable_warnings(retroblast)
include(cmake/BuildAdditionalCores.cmake)

# -----------------------------------------------------------------------------
# Tests
# -----------------------------------------------------------------------------
if(RETROBLAST_BUILD_TESTS)
    enable_testing()

    function(retroblast_add_test target source)
        add_executable(${target} ${source})
        target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
        retroblast_enable_warnings(${target})
        add_test(NAME ${target} COMMAND ${target})
    endfunction()

    retroblast_add_test(retroblast_console_tests tests/ConsoleSupportTests.cpp)
    target_link_libraries(retroblast_console_tests PRIVATE retroblast_emulation_host retroblast_storage)
    set_tests_properties(retroblast_console_tests PROPERTIES TIMEOUT 30)
    if(TARGET retroblast_additional_cores AND NOT CMAKE_CROSSCOMPILING)
        add_dependencies(retroblast_console_tests retroblast_additional_cores)
        target_compile_definitions(retroblast_console_tests PRIVATE
            RETROBLAST_TEST_CORE_DIRECTORY="${CMAKE_CURRENT_BINARY_DIR}/cores"
            RETROBLAST_TEST_CORE_SUFFIX="${CMAKE_SHARED_LIBRARY_SUFFIX}")
    endif()

    retroblast_add_test(retroblast_input_tests tests/InputRoutingTests.cpp)
    target_link_libraries(retroblast_input_tests PRIVATE
        retroblast_input
        retroblast_console_adapters
    )

    retroblast_add_test(retroblast_cheat_tests tests/CheatTranslationTests.cpp)
    target_link_libraries(retroblast_cheat_tests PRIVATE
        retroblast_console_adapters
        retroblast_storage
    )

    retroblast_add_test(retroblast_storage_tests tests/StorageTests.cpp)
    target_link_libraries(retroblast_storage_tests PRIVATE
        retroblast_storage
        retroblast_console_adapters
    )

    retroblast_add_test(retroblast_host_tests tests/LibretroHostTests.cpp)
    target_link_libraries(retroblast_host_tests PRIVATE
        retroblast_emulation_host
        retroblast_console_adapters
        retroblast_input
        retroblast_storage
    )
    if(RETROBLAST_BUILD_FCEUMM AND NOT RETROBLAST_STATIC_CORES)
        add_dependencies(retroblast_host_tests fceumm_libretro)
        target_compile_definitions(retroblast_host_tests PRIVATE
            RETROBLAST_TEST_FCEUMM_PATH="$<TARGET_FILE:fceumm_libretro>"
        )
    endif()

    retroblast_add_test(retroblast_frontend_tests tests/FrontendUiTests.cpp)
    target_link_libraries(retroblast_frontend_tests PRIVATE
        retroblast_frontend_tv
        retroblast_platform
    )
    if(APPLE OR UNIX)
        set_tests_properties(retroblast_frontend_tests PROPERTIES
            ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy"
        )
    endif()
endif()
