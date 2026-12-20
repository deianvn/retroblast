#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace retroblast::host {

// Thread-safe interleaved stereo PCM ring buffer (int16_t L/R pairs).
// Overruns drop the oldest samples so audio latency stays tightly bounded.
class AudioRingBuffer {
public:
    explicit AudioRingBuffer(std::size_t capacityFrames = 16384);

    void pushFrames(const std::int16_t* stereoInterleaved, std::size_t frameCount);
    std::size_t popFrames(std::int16_t* outStereoInterleaved, std::size_t maxFrames);
    std::size_t availableFrames() const;
    std::size_t capacityFrames() const noexcept;
    double fillRatio() const;
    std::uint64_t droppedFrames() const;
    void resetCapacity(std::size_t capacityFrames);
    void clear();

private:
    mutable std::mutex mutex_;
    std::vector<std::int16_t> samples_;
    std::size_t capacityFrames_ { 0 };
    std::size_t readFrame_ { 0 };
    std::size_t writeFrame_ { 0 };
    std::size_t countFrames_ { 0 };
    std::uint64_t droppedFrames_ { 0 };
};

} // namespace retroblast::host
