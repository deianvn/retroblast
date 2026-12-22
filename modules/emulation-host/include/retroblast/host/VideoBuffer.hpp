#pragma once

#include <libretro.h>

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace retroblast::host {

struct VideoFrame {
    std::uint32_t width { 0 };
    std::uint32_t height { 0 };
    float aspectRatio { 4.0f / 3.0f };
    std::uint64_t frameIndex { 0 };
    // Tightly packed RGBA bytes for Kit2D texture uploads.
    std::vector<std::uint8_t> rgbaPixels;
};

class VideoBuffer {
public:
    void submitRgbaFrame(std::vector<std::uint8_t> pixels, unsigned width, unsigned height, float aspect) {
        std::lock_guard<std::mutex> lock(mutex_);
        front_ = {width, height, aspect, ++frameCounter_, std::move(pixels)};
    }
    void submitLibretroFrame(
        const void* data,
        unsigned width,
        unsigned height,
        std::size_t pitch,
        retro_pixel_format format,
        float aspectRatio
    ) {
        std::lock_guard<std::mutex> lock(mutex_);
        ++frameCounter_;
        if (!data || width == 0 || height == 0) {
            // Libretro allows null data to signal a duplicated frame.
            front_.frameIndex = frameCounter_;
            return;
        }

        const std::size_t requiredBytes = static_cast<std::size_t>(width) * height * 4;
        back_.rgbaPixels.resize(requiredBytes);
        back_.width = width;
        back_.height = height;
        back_.aspectRatio = aspectRatio > 0.0f ? aspectRatio : (4.0f / 3.0f);
        back_.frameIndex = frameCounter_;

        const auto* srcBytes = static_cast<const std::uint8_t*>(data);
        auto* dst = back_.rgbaPixels.data();

        for (unsigned y = 0; y < height; ++y) {
            const auto* row = srcBytes + static_cast<std::size_t>(y) * pitch;
            auto* dstRow = dst + static_cast<std::size_t>(y) * width * 4;

            if (format == RETRO_PIXEL_FORMAT_XRGB8888) {
                const auto* pixels = reinterpret_cast<const std::uint32_t*>(row);
                for (unsigned x = 0; x < width; ++x) {
                    const std::uint32_t px = pixels[x];
                    dstRow[x * 4 + 0] = static_cast<std::uint8_t>((px >> 16) & 0xFFu);
                    dstRow[x * 4 + 1] = static_cast<std::uint8_t>((px >> 8) & 0xFFu);
                    dstRow[x * 4 + 2] = static_cast<std::uint8_t>(px & 0xFFu);
                    dstRow[x * 4 + 3] = 0xFFu;
                }
            } else if (format == RETRO_PIXEL_FORMAT_RGB565) {
                const auto* pixels = reinterpret_cast<const std::uint16_t*>(row);
                for (unsigned x = 0; x < width; ++x) {
                    const std::uint16_t px = pixels[x];
                    const std::uint8_t r5 = static_cast<std::uint8_t>((px >> 11) & 0x1Fu);
                    const std::uint8_t g6 = static_cast<std::uint8_t>((px >> 5) & 0x3Fu);
                    const std::uint8_t b5 = static_cast<std::uint8_t>(px & 0x1Fu);
                    dstRow[x * 4 + 0] = static_cast<std::uint8_t>((r5 << 3) | (r5 >> 2));
                    dstRow[x * 4 + 1] = static_cast<std::uint8_t>((g6 << 2) | (g6 >> 4));
                    dstRow[x * 4 + 2] = static_cast<std::uint8_t>((b5 << 3) | (b5 >> 2));
                    dstRow[x * 4 + 3] = 0xFFu;
                }
            } else {
                // Default libretro format: RETRO_PIXEL_FORMAT_0RGB1555
                const auto* pixels = reinterpret_cast<const std::uint16_t*>(row);
                for (unsigned x = 0; x < width; ++x) {
                    const std::uint16_t px = pixels[x];
                    const std::uint8_t r5 = static_cast<std::uint8_t>((px >> 10) & 0x1Fu);
                    const std::uint8_t g5 = static_cast<std::uint8_t>((px >> 5) & 0x1Fu);
                    const std::uint8_t b5 = static_cast<std::uint8_t>(px & 0x1Fu);
                    dstRow[x * 4 + 0] = static_cast<std::uint8_t>((r5 << 3) | (r5 >> 2));
                    dstRow[x * 4 + 1] = static_cast<std::uint8_t>((g5 << 3) | (g5 >> 2));
                    dstRow[x * 4 + 2] = static_cast<std::uint8_t>((b5 << 3) | (b5 >> 2));
                    dstRow[x * 4 + 3] = 0xFFu;
                }
            }
        }

        std::swap(front_, back_);
    }

    bool copyLatest(VideoFrame& outFrame, std::uint64_t& lastSeenFrame) const {
        std::lock_guard<std::mutex> lock(mutex_);
        if (front_.frameIndex == 0 || front_.frameIndex == lastSeenFrame) {
            return false;
        }
        outFrame = front_;
        lastSeenFrame = front_.frameIndex;
        return true;
    }

    VideoFrame snapshot() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return front_;
    }

    void clear() {
        std::lock_guard<std::mutex> lock(mutex_);
        front_ = {};
        back_ = {};
        frameCounter_ = 0;
    }

private:
    mutable std::mutex mutex_;
    VideoFrame front_;
    VideoFrame back_;
    std::uint64_t frameCounter_ { 0 };
};

} // namespace retroblast::host
