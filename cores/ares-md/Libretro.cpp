#include <libretro.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <string_view>
#include <vector>

#include <md/md.cpp>

namespace {
namespace md = ares::MegaDrive;
using namespace ares;
static_assert(!SH2::Accuracy::Recompiler);

retro_environment_t environment;
retro_video_refresh_t drawFrame;
retro_audio_sample_batch_t submitAudio;
retro_audio_sample_t submitSample;
retro_input_poll_t pollInput;
retro_input_state_t readInput;

struct Genesis final : ares::Platform {
    Node::System root;
    VFS::Pak cart;
    std::vector<Node::Audio::Stream> streams;
    std::vector<int16_t> samples;
    std::array<bool, 2> connected{true, true};
    bool pal = false;
    size_t stateSize = 0;

    VFS::Pak pak(Node::Object node) override {
        if (node->name() == "Mega Drive Cartridge")
            return cart;
        return std::make_shared<vfs::directory>();
    }

    void video(Node::Video::Screen, const u32 *data, u32 pitch, u32 width, u32 height) override {
        drawFrame(data, width, height, pitch);
    }

    void input(Node::Input::Input node) override {
        auto button = node->cast<Node::Input::Button>();
        if (!button)
            return;
        auto pad = node->parent().lock();
        if (!pad || pad->name() != "Fighting Pad")
            return;
        const unsigned port = pad->parent().lock() == md::controllerPort2.port ? 1 : 0;
        // Indexed by RetroPad ID, matching StandardConsoleAdapter (C uses R).
        static constexpr const char *names[] = {"A",    "X",     "Mode", "Start", "Up", "Down",
                                                "Left", "Right", "B",    "Y",     "Z",  "C"};
        for (unsigned i = 0; i < std::size(names); ++i) {
            if (node->name() == names[i]) {
                button->setValue(connected[port] && readInput(port, RETRO_DEVICE_JOYPAD, 0, i));
                return;
            }
        }
    }

    void audio(Node::Audio::Stream) override {
        if (streams.empty())
            return;
        while (std::all_of(streams.begin(), streams.end(), [](const auto &s) { return s->pending(); })) {
            double left = 0, right = 0;
            for (const auto &stream : streams) {
                double pair[2]{};
                const auto channels = stream->read(pair);
                left += pair[0];
                right += pair[channels == 1 ? 0 : 1];
            }
            for (double value : {left, right})
                samples.push_back(static_cast<int16_t>(std::clamp(value, -1.0, 1.0) * 32767));
        }
    }

    void run() {
        pollInput();
        samples.clear();
        root->run();
        if (submitAudio)
            submitAudio(samples.data(), samples.size() / 2);
        else if (submitSample)
            for (size_t i = 0; i < samples.size(); i += 2)
                submitSample(samples[i], samples[i + 1]);
    }

    void addSaveRam(const std::vector<u8> &rom) {
        if (rom[0x1b0] != 'R' || rom[0x1b1] != 'A')
            return;
        auto address = [&](unsigned i) {
            return (u32(rom[i]) << 24) | (u32(rom[i + 1]) << 16) | (u32(rom[i + 2]) << 8) | rom[i + 3];
        };
        const u32 first = address(0x1b4), last = address(0x1b8);
        if (last <= first || last > 0xffffff || last - first >= 0x20000)
            return;
        const bool word = (first ^ last) & 1;
        const u32 length = word ? last - first + 1 : (last - first) / 2 + 1;
        cart->append("save.ram", length);
        auto ram = cart->read("save.ram");
        ram->setAttribute("address", first & ~1u);
        ram->setAttribute("enable", first >= rom.size());
        ram->setAttribute("mode", word ? "word" : (first & 1) ? "lower" : "upper");
    }

    bool load(const retro_game_info &game) {
        if (!game.data || game.size < 0x204 || game.size > 0x1000200)
            return false;
        const auto *bytes = static_cast<const u8 *>(game.data);
        std::vector<u8> rom(game.size);
        if (game.size % 16384 == 512 && game.size > 16384 && std::memcmp(bytes + 0x100, "SEGA", 4)) {
            rom.resize(game.size - 512);
            for (size_t i = 0; i < rom.size(); i += 16384)
                for (size_t j = 0; j < 8192; ++j) {
                    rom[i + 2 * j] = bytes[512 + i + 8192 + j];
                    rom[i + 2 * j + 1] = bytes[512 + i + j];
                }
        } else
            std::memcpy(rom.data(), bytes, game.size);
        if (rom.size() % 2)
            rom.push_back(0xff);
        const std::string_view header(reinterpret_cast<const char *>(rom.data() + 0x100), 16);
        if (!header.starts_with("SEGA") || header.starts_with("SEGA 32X"))
            return false;
        const std::string_view region(reinterpret_cast<const char *>(rom.data() + 0x1f0), 3);
        const bool usa = region.find('U') != region.npos && region != "EUR";
        pal = !usa && (region[0] == 'E' || region[0] == '8');
        const char *mode = pal ? "PAL" : !usa && (region[0] == 'J' || region[0] == '1') ? "NTSC-J" : "NTSC-U";
        cart = std::make_shared<vfs::directory>();
        cart->setAttribute("title", "Genesis cartridge");
        cart->setAttribute("region", mode);
        cart->setAttribute("bootable", true);
        cart->append("program.rom", std::span<const u8>(rom));
        addSaveRam(rom);
        md::option("TMSS", "false");
        if (!md::load(root, string{"[Sega] Mega Drive (", mode, ")"})) {
            unload();
            return false;
        }
        // Ares defaults to exposing the analog overscan region, including
        // palette writes made during blanking. Present its active viewport
        // instead; the VDP handles PAL/NTSC and interlaced dimensions itself.
        for (auto screen : root->find<Node::Video::Screen>())
            screen->setOverscan(false);
        md::cartridgeSlot.port->allocate();
        md::cartridgeSlot.port->connect();
        for (auto port : {md::controllerPort1.port, md::controllerPort2.port}) {
            port->allocate("Fighting Pad");
            port->connect();
        }
        root->power();
        streams = root->find<Node::Audio::Stream>();
        for (auto &stream : streams)
            stream->setResamplerFrequency(48000);
        return true;
    }

    std::pair<void *, size_t> ram() {
        if (!root)
            return {};
        auto *board = dynamic_cast<md::Board::Standard *>(md::cartridge.board.get());
        if (!board)
            return {};
        if (board->wram)
            return {board->wram.data(), board->wram.size() * 2};
        if (board->uram)
            return {board->uram.data(), board->uram.size()};
        if (board->lram)
            return {board->lram.data(), board->lram.size()};
        return {};
    }

    void unload() {
        streams.clear();
        if (root)
            root->unload();
        root.reset();
        cart.reset();
        stateSize = 0;
    }
} console;
} // namespace

RETRO_API unsigned retro_api_version() {
    return RETRO_API_VERSION;
}
RETRO_API void retro_set_environment(retro_environment_t cb) {
    environment = cb;
}
RETRO_API void retro_set_video_refresh(retro_video_refresh_t cb) {
    drawFrame = cb;
}
RETRO_API void retro_set_audio_sample(retro_audio_sample_t cb) {
    submitSample = cb;
}
RETRO_API void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) {
    submitAudio = cb;
}
RETRO_API void retro_set_input_poll(retro_input_poll_t cb) {
    pollInput = cb;
}
RETRO_API void retro_set_input_state(retro_input_state_t cb) {
    readInput = cb;
}
RETRO_API void retro_init() {
    ares::platform = &console;
}
RETRO_API void retro_deinit() {
    console.unload();
    ares::platform = nullptr;
}
RETRO_API void retro_get_system_info(retro_system_info *info) {
    *info = {"ares MD", "99a40a48", "md|gen|bin|smd", false, false};
}
RETRO_API void retro_get_system_av_info(retro_system_av_info *info) {
    *info = {{320, 224, 1600, 600, 4.0f / 3}, {console.pal ? 49.701 : 59.923, 48000}};
}
RETRO_API unsigned retro_get_region() {
    return console.pal ? RETRO_REGION_PAL : RETRO_REGION_NTSC;
}
RETRO_API void retro_set_controller_port_device(unsigned port, unsigned device) {
    if (port < 2)
        console.connected[port] = device != RETRO_DEVICE_NONE;
}
RETRO_API bool retro_load_game(const retro_game_info *game) {
    retro_pixel_format format = RETRO_PIXEL_FORMAT_XRGB8888;
    return game && environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format) && console.load(*game);
}
RETRO_API bool retro_load_game_special(unsigned, const retro_game_info *, size_t) {
    return false;
}
RETRO_API void retro_unload_game() {
    console.unload();
}
RETRO_API void retro_run() {
    console.run();
}
RETRO_API void retro_reset() {
    console.root->power(true);
}
RETRO_API void retro_cheat_reset() {}
RETRO_API void retro_cheat_set(unsigned, bool, const char *) {}
RETRO_API void *retro_get_memory_data(unsigned id) {
    return id == RETRO_MEMORY_SAVE_RAM ? console.ram().first : nullptr;
}
RETRO_API size_t retro_get_memory_size(unsigned id) {
    return id == RETRO_MEMORY_SAVE_RAM ? console.ram().second : 0;
}
RETRO_API size_t retro_serialize_size() {
    if (!console.root)
        return 0;
    if (!console.stateSize)
        console.stateSize = console.root->serialize().size();
    return console.stateSize;
}
RETRO_API bool retro_serialize(void *data, size_t size) {
    if (!data || !console.root)
        return false;
    auto state = console.root->serialize();
    if (state.size() != size)
        return false;
    std::memcpy(data, state.data(), size);
    return true;
}
RETRO_API bool retro_unserialize(const void *data, size_t size) {
    if (!data || !size || size != retro_serialize_size())
        return false;
    nall::serializer state(static_cast<const u8 *>(data), size);
    return console.root->unserialize(state);
}
