# PS1, Genesis and N64 use separately signed bundled frameworks on tvOS.
# Each keeps its retro_* exports and is built without dynamic recompilers/JIT.
if(CMAKE_SYSTEM_NAME STREQUAL "tvOS" AND RETROBLAST_BUILD_ADDITIONAL_CORES)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(_psx_framework_dir "${CMAKE_CURRENT_BINARY_DIR}/psx-frameworks")
    add_custom_target(retroblast_psx_frameworks
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/scripts/build_cores.py"
            --platform tvos --only mednafen_psx pcsx_rearmed ares_md mupen64plus_next
            --build-dir "${CMAKE_CURRENT_BINARY_DIR}/psx-core-build"
            --output-dir "${_psx_framework_dir}"
        BYPRODUCTS
            "${_psx_framework_dir}/mupen64plus_next_libretro.framework/mupen64plus_next_libretro"
            "${_psx_framework_dir}/ares_md_libretro.framework/ares_md_libretro"
            "${_psx_framework_dir}/mednafen_psx_libretro.framework/mednafen_psx_libretro"
            "${_psx_framework_dir}/pcsx_rearmed_libretro.framework/pcsx_rearmed_libretro"
        USES_TERMINAL VERBATIM)
    foreach(_core IN ITEMS mednafen_psx pcsx_rearmed ares_md mupen64plus_next)
        set(_framework "${_psx_framework_dir}/${_core}_libretro.framework")
        # These are built by an external Makefile and loaded with dlopen;
        # embed their framework paths without linking retro_* into the app.
        set_property(TARGET retroblast APPEND PROPERTY XCODE_EMBED_FRAMEWORKS "${_framework}")
        # Also stage frameworks for non-Xcode generators. Xcode signs on copy.
        if(NOT CMAKE_GENERATOR STREQUAL "Xcode")
            add_custom_command(TARGET retroblast POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_directory "${_framework}"
                    "$<TARGET_BUNDLE_DIR:retroblast>/Frameworks/${_core}_libretro.framework")
        endif()
    endforeach()
    add_dependencies(retroblast retroblast_psx_frameworks)
    add_custom_command(TARGET retroblast POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${_psx_framework_dir}/licenses"
            "$<TARGET_BUNDLE_DIR:retroblast>/licenses")
    set_target_properties(retroblast PROPERTIES
        XCODE_EMBED_FRAMEWORKS_CODE_SIGN_ON_COPY YES
        BUILD_RPATH "@executable_path/Frameworks"
        INSTALL_RPATH "@executable_path/Frameworks")
endif()
