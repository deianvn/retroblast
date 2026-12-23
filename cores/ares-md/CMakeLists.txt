cmake_minimum_required(VERSION 3.24)
project(GenesisCore LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
find_package(Threads REQUIRED)
option(ARES_MD_BUILD_TESTS "Build device-side ARM32 coroutine regression test" OFF)

# The upstream desktop project also builds UI, firmware resources and other
# consoles. Only compile the engine units used by the cartridge system here.
set(engine "${ARES_SOURCE}/ares")
set(overlay "${CMAKE_CURRENT_BINARY_DIR}/include")
file(MAKE_DIRECTORY "${overlay}/ares" "${overlay}/nall/recompiler/generic")
function(adapt path from to)
    file(READ "${path}" contents)
    string(FIND "${contents}" "${from}" offset)
    if(offset EQUAL -1)
        message(FATAL_ERROR "Review ares integration: expected configuration not found in ${path}")
    endif()
    string(REPLACE "${from}" "${to}" contents "${contents}")
    file(WRITE "${path}" "${contents}")
endfunction()

# Keep callbacks on the thread executing retro_run. The shared MD hardware
# includes SH2 declarations even without 32X; do not link any code generator.
configure_file("${engine}/ares/ares.hpp" "${overlay}/ares/ares.hpp" COPYONLY)
adapt("${overlay}/ares/ares.hpp" "bool Threaded = true" "bool Threaded = false")
configure_file("${ARES_SOURCE}/nall/nall/memory.hpp" "${overlay}/nall/memory.hpp" COPYONLY)
adapt("${overlay}/nall/memory.hpp" "#if defined(PLATFORM_MACOS)" "#if 0 // No JIT in the cartridge interpreter")
file(COPY "${engine}/component/processor/sh2" DESTINATION "${overlay}/component/processor")
set(sh2 "${overlay}/component/processor/sh2")
adapt("${sh2}/accuracy.hpp" "bool Interpreter = 0" "bool Interpreter = 1")
adapt("${sh2}/sh2.cpp" "#include \"recompiler.cpp\"" "")
set(generic "nall/recompiler/generic")
file(COPY "${ARES_SOURCE}/nall/${generic}" DESTINATION "${overlay}/nall/recompiler")
adapt("${overlay}/${generic}/generic.hpp" "~generic() { resetCompiler(); }" "~generic() = default;")

set(libco "${ARES_SOURCE}/libco/libco.c")
if(ANDROID AND ANDROID_ABI STREQUAL "armeabi-v7a")
    configure_file("${libco}" "${overlay}/libco/libco.c" COPYONLY)
    configure_file("${ARES_SOURCE}/libco/arm.c" "${overlay}/libco/arm.c" COPYONLY)
    # Spill ABI-preserved VFP registers onto each coroutine's own stack.
    adapt("${overlay}/libco/arm.c"
        "  co_swap(co_active_handle = handle, co_previous_handle);"
        "  co_swap(co_active_handle = handle, co_previous_handle);\n  __asm__ volatile(\"\" ::: \"d8\", \"d9\", \"d10\", \"d11\", \"d12\", \"d13\", \"d14\", \"d15\");")
    set(libco "${overlay}/libco/libco.c")
endif()

add_library(ares_md_libretro SHARED
    Libretro.cpp
    Runtime.cpp
    "${libco}"
    "${ARES_SOURCE}/nall/nall/random.cpp"
    "${ARES_SOURCE}/nall/nall/instruction-set.cpp"
    "${ARES_SOURCE}/thirdparty/qon/qon.cpp"
    "${engine}/component/processor/m68000/m68000.cpp"
    "${engine}/component/processor/z80/z80.cpp"
    "${engine}/component/processor/ssp1601/ssp1601.cpp"
    "${sh2}/sh2.cpp"
    "${engine}/component/audio/sn76489/sn76489.cpp"
    "${engine}/component/audio/ym2612/ym2612.cpp"
    "${engine}/component/eeprom/m24c/m24c.cpp")
target_include_directories(ares_md_libretro SYSTEM PRIVATE
    "${overlay}" "${engine}" "${ARES_SOURCE}" "${ARES_SOURCE}/libco" "${ARES_SOURCE}/nall" "${ARES_SOURCE}/thirdparty"
    "../../third_party/libretro-fceumm/src/drivers/libretro/libretro-common/include")
target_compile_definitions(ares_md_libretro PRIVATE PROFILE_ACCURACY LIBCO_MP)
if(ANDROID AND ANDROID_ABI STREQUAL "armeabi-v7a")
    # libco's ARM swap is raw ARM instructions; Thumb compilation can relax its
    # indirect call into a Thumb branch without the required instruction switch.
    set_source_files_properties("${libco}" PROPERTIES COMPILE_OPTIONS "-marm")
    if(ARES_MD_BUILD_TESTS)
        add_executable(ares-md-arm32-coroutine-tests
            ../../tests/Arm32CoroutineTests.c
            "${libco}")
        target_include_directories(ares-md-arm32-coroutine-tests PRIVATE "${ARES_SOURCE}/libco")
        target_compile_definitions(ares-md-arm32-coroutine-tests PRIVATE LIBCO_MP)
    endif()
endif()
target_link_libraries(ares_md_libretro PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
set_target_properties(ares_md_libretro PROPERTIES PREFIX "")
if(APPLE)
    target_link_options(ares_md_libretro PRIVATE -Wl,-dead_strip)
else()
    target_compile_options(ares_md_libretro PRIVATE -ffunction-sections)
    target_link_options(ares_md_libretro PRIVATE -Wl,--no-undefined -Wl,--gc-sections)
endif()
if(ANDROID)
    target_link_options(ares_md_libretro PRIVATE -Wl,-z,max-page-size=16384)
endif()
