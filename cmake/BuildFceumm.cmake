# Builds libretro-fceumm from the third_party/libretro-fceumm submodule.
# Supports:
# - Shared/module library (.dylib on macOS, .so on Android TV / Linux)
# - Static library (RETROBLAST_STATIC_CORES=ON, e.g. single-core tvOS builds)
# - Embedded tvOS framework (RETROBLAST_TVOS_EMBEDDED_FRAMEWORKS=ON)

function(retroblast_add_fceumm_core)
    set(FCEUMM_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libretro-fceumm")
    set(CORE_DIR "${FCEUMM_ROOT}/src")
    set(LIBRETRO_COMM_DIR "${CORE_DIR}/drivers/libretro/libretro-common")

    if(NOT EXISTS "${CORE_DIR}/drivers/libretro/libretro.c")
        message(FATAL_ERROR
            "Missing third_party/libretro-fceumm submodule. "
            "Run: git submodule update --init --recursive")
    endif()

    file(GLOB FCEUMM_BOARD_SOURCES CONFIGURE_DEPENDS "${CORE_DIR}/boards/*.c")
    file(GLOB FCEUMM_INPUT_SOURCES CONFIGURE_DEPENDS "${CORE_DIR}/input/*.c")

    set(FCEUMM_SOURCES
        ${FCEUMM_BOARD_SOURCES}
        ${FCEUMM_INPUT_SOURCES}
        "${CORE_DIR}/drivers/libretro/libretro.c"
        "${CORE_DIR}/drivers/libretro/libretro_dipswitch.c"
        "${CORE_DIR}/cart.c"
        "${CORE_DIR}/cheat.c"
        "${CORE_DIR}/crc32.c"
        "${CORE_DIR}/fceu-endian.c"
        "${CORE_DIR}/fceu-memory.c"
        "${CORE_DIR}/fceu.c"
        "${CORE_DIR}/fds.c"
        "${CORE_DIR}/fds_apu.c"
        "${CORE_DIR}/file.c"
        "${CORE_DIR}/filter.c"
        "${CORE_DIR}/general.c"
        "${CORE_DIR}/input.c"
        "${CORE_DIR}/md5.c"
        "${CORE_DIR}/nsf.c"
        "${CORE_DIR}/palette.c"
        "${CORE_DIR}/ppu.c"
        "${CORE_DIR}/sound.c"
        "${CORE_DIR}/state.c"
        "${CORE_DIR}/video.c"
        "${CORE_DIR}/vsuni.c"
        "${CORE_DIR}/ines.c"
        "${CORE_DIR}/unif.c"
        "${CORE_DIR}/x6502.c"
        "${CORE_DIR}/ntsc/nes_ntsc.c"
    )

    set(FCEUMM_LIBRETRO_COMMON_SOURCES
        "${LIBRETRO_COMM_DIR}/compat/compat_posix_string.c"
        "${LIBRETRO_COMM_DIR}/compat/compat_snprintf.c"
        "${LIBRETRO_COMM_DIR}/compat/compat_strcasestr.c"
        "${LIBRETRO_COMM_DIR}/compat/compat_strl.c"
        "${LIBRETRO_COMM_DIR}/compat/fopen_utf8.c"
        "${LIBRETRO_COMM_DIR}/encodings/encoding_utf.c"
        "${LIBRETRO_COMM_DIR}/file/file_path.c"
        "${LIBRETRO_COMM_DIR}/file/file_path_io.c"
        "${LIBRETRO_COMM_DIR}/streams/file_stream.c"
        "${LIBRETRO_COMM_DIR}/streams/file_stream_transforms.c"
        "${LIBRETRO_COMM_DIR}/string/stdstring.c"
        "${LIBRETRO_COMM_DIR}/time/rtime.c"
        "${LIBRETRO_COMM_DIR}/vfs/vfs_implementation.c"
    )

    list(APPEND FCEUMM_SOURCES ${FCEUMM_LIBRETRO_COMMON_SOURCES})

    if(RETROBLAST_STATIC_CORES)
        add_library(fceumm_libretro STATIC ${FCEUMM_SOURCES})
        target_compile_definitions(fceumm_libretro PRIVATE STATIC_LINKING=1)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "tvOS" AND RETROBLAST_TVOS_EMBEDDED_FRAMEWORKS)
        add_library(fceumm_libretro SHARED ${FCEUMM_SOURCES})
        set_target_properties(fceumm_libretro PROPERTIES
            FRAMEWORK TRUE
            FRAMEWORK_VERSION A
            MACOSX_FRAMEWORK_IDENTIFIER "com.retroblast.core.fceumm"
            OUTPUT_NAME "fceumm_libretro"
        )
    else()
        add_library(fceumm_libretro MODULE ${FCEUMM_SOURCES})
        if(ANDROID)
            set_target_properties(fceumm_libretro PROPERTIES
                PREFIX "lib"
                OUTPUT_NAME "fceumm_libretro"
                SUFFIX ".so"
            )
        elseif(APPLE)
            set_target_properties(fceumm_libretro PROPERTIES
                PREFIX ""
                OUTPUT_NAME "fceumm_libretro"
                SUFFIX ".dylib"
            )
        else()
            set_target_properties(fceumm_libretro PROPERTIES
                PREFIX ""
                OUTPUT_NAME "fceumm_libretro"
                SUFFIX ".so"
            )
        endif()
    endif()

    target_include_directories(fceumm_libretro PRIVATE
        "${CORE_DIR}/drivers/libretro"
        "${LIBRETRO_COMM_DIR}/include"
        "${CORE_DIR}"
        "${CORE_DIR}/input"
        "${CORE_DIR}/boards"
        "${CORE_DIR}/ntsc"
    )

    target_compile_definitions(fceumm_libretro PRIVATE
        __LIBRETRO__=1
        PATH_MAX=1024
        FCEU_VERSION_NUMERIC=9900
        FRONTEND_SUPPORTS_RGB888=1
        HAVE_NTSC_FILTER=1
    )

    if(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
        target_compile_definitions(fceumm_libretro PRIVATE IOS=1)
    endif()

    set_target_properties(fceumm_libretro PROPERTIES
        C_STANDARD 11
        POSITION_INDEPENDENT_CODE ON
    )

    if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
        target_compile_options(fceumm_libretro PRIVATE
            -Wno-write-strings
            -Wno-sign-compare
            -Wno-unused-parameter
            -Wno-unused-variable
            -Wno-unused-function
            -Wno-implicit-fallthrough
            -Wno-missing-field-initializers
            -Wno-parentheses
        )
    endif()

    if(UNIX AND NOT APPLE)
        target_link_libraries(fceumm_libretro PRIVATE m)
    endif()
endfunction()
