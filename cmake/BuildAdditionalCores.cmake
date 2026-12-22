# Pinned upstream builds are isolated from the frontend's CMake settings.
option(RETROBLAST_BUILD_ADDITIONAL_CORES "Build SNES, Sega, GB/GBC/GBA, PS1 and N64 cores" ON)
set(RETROBLAST_PREBUILT_CORE_DIR "" CACHE PATH "Directory containing prebuilt libretro cores for this target")
if(RETROBLAST_PREBUILT_CORE_DIR)
    # Android Gradle packages these through jniLibs; native builds stage them below.
    add_custom_target(retroblast_additional_cores
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${RETROBLAST_PREBUILT_CORE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/cores")
elseif(RETROBLAST_BUILD_ADDITIONAL_CORES AND NOT CMAKE_CROSSCOMPILING AND UNIX)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_custom_target(retroblast_additional_cores
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/scripts/build_cores.py"
            --build-dir "${CMAKE_CURRENT_BINARY_DIR}/cores"
            --output-dir "${CMAKE_CURRENT_BINARY_DIR}/cores"
        USES_TERMINAL VERBATIM)
elseif(RETROBLAST_BUILD_ADDITIONAL_CORES AND NOT CMAKE_SYSTEM_NAME STREQUAL "tvOS")
    message(STATUS "Additional cores: supply RETROBLAST_PREBUILT_CORE_DIR (Android: scripts/build_cores.py --platform android)")
endif()
if(TARGET retroblast_additional_cores)
    add_dependencies(retroblast retroblast_additional_cores)
endif()
