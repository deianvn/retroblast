#pragma once
#include <cstdint>
#include <vector>

namespace retroblast::test {
namespace detail {
    inline std::vector<std::uint8_t> makeN64FramebufferRom(bool rdpReadback) {
        std::vector<std::uint8_t> bytes(1024 * 1024, 0);
        const auto word = [&](unsigned offset, std::uint32_t value) {
            for (unsigned i = 0; i < 4; ++i)
                bytes[offset + i] = static_cast<std::uint8_t>(value >> (24 - 8 * i));
        };
        word(0, 0x80371240);
        word(4, 0xf);
        word(8, 0x80000400);
        unsigned pc = 0x40;
        const auto emit = [&](std::uint32_t instruction) {
            word(pc, instruction);
            pc += 4;
        };
        // Original boot program: fill a 320x240 RGBA5551 framebuffer red.
        emit(0x3c088001);
        emit(0x3c09f801);
        emit(0x3529f801);
        emit(0x340a9600);
        emit(0xad090000);
        emit(0x25080004);
        emit(0x254affff);
        emit(0x1540fffc);
        emit(0);
        const auto setVi = [&](unsigned offset, unsigned value) {
            emit(0x3c08a440);
            emit(0x3c090000 | (value >> 16));
            emit(0x35290000 | (value & 0xffff));
            emit(0xad090000 | offset);
        };
        setVi(0x00, 0x3202);
        setVi(0x04, 0x10000);
        setVi(0x08, 320);
        setVi(0x0c, 2);
        setVi(0x14, 0x03e52239);
        setVi(0x18, 525);
        setVi(0x1c, 0x0c15);
        setVi(0x20, 0x0c150c15);
        setVi(0x24, 0x006c02ec);
        setVi(0x28, 0x002501ff);
        setVi(0x30, 0x200);
        setVi(0x34, 0x400);
        if (rdpReadback) {
            // A one-cycle rectangle must reach RDRAM through GPU readback,
            // unlike fill-cycle rectangles that the plugin also mirrors on the CPU.
            const std::uint32_t commands[] {
                0xff10013f, 0x00010000, 0xed000000, 0x005003c0,
                0xef000000, 0x00000000, 0xfcffffff, 0xfffdf6fb,
                0xfa000000, 0x00ff00ff,
                0xf64fc3bc, 0x00000000, 0xe9000000, 0x00000000
            };
            emit(0x3c08a002);
            unsigned offset {};
            for (const auto value : commands) {
                emit(0x3c090000 | (value >> 16));
                emit(0x35290000 | (value & 0xffff));
                emit(0xad090000 | offset);
                offset += 4;
            }
            emit(0x3c08a410);
            emit(0x34090001);
            emit(0xad09000c);
            emit(0x3c090002);
            emit(0xad090000);
            emit(0x35290038);
            emit(0xad090004);
            // Let VI establish the main-buffer geometry before the copy-producing submission.
            emit(0x3c08a440);
            for (unsigned frame = 0; frame < 2; ++frame) {
                for (const auto branch : { 0x1540fffcu, 0x1140fffcu }) {
                    emit(0x8d090010);
                    emit(0x312903ff);
                    emit(0x2d2a0064);
                    emit(branch);
                    emit(0);
                }
            }
            emit(0x3c08a410);
            emit(0x3c090002);
            emit(0xad090000);
            emit(0x35290038);
            emit(0xad090004);
        }
        emit(0x1000ffff);
        emit(0);
        bytes[0x3e] = 'E';
        return bytes;
    }
}
    inline std::vector<std::uint8_t> makeN64FramebufferRom() {
        return detail::makeN64FramebufferRom(false);
    }
    inline std::vector<std::uint8_t> makeN64RdpReadbackRom() {
        return detail::makeN64FramebufferRom(true);
    }
} // namespace retroblast::test
