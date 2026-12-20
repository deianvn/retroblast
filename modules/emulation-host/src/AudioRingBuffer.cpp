#include "retroblast/host/AudioRingBuffer.hpp"

#include <algorithm>
#include <cstring>

namespace retroblast::host {

AudioRingBuffer::AudioRingBuffer(std::size_t capacityFrames)
    : samples_(std::max<std::size_t>(capacityFrames, 1024) * 2, 0),
      capacityFrames_(std::max<std::size_t>(capacityFrames, 1024)) {
}

void AudioRingBuffer::pushFrames(const std::int16_t* stereoInterleaved, std::size_t frameCount) {
    if (!stereoInterleaved || frameCount == 0) {
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (frameCount >= capacityFrames_) {
        const std::size_t skip = frameCount - capacityFrames_;
        droppedFrames_ += countFrames_ + skip;
        const std::int16_t* tail = stereoInterleaved + skip * 2;
        std::memcpy(samples_.data(), tail, capacityFrames_ * 2 * sizeof(std::int16_t));
        readFrame_ = 0;
        writeFrame_ = 0;
        countFrames_ = capacityFrames_;
        return;
    }

    const std::size_t freeFrames = capacityFrames_ - countFrames_;
    if (frameCount > freeFrames) {
        const std::size_t overflow = frameCount - freeFrames;
        readFrame_ = (readFrame_ + overflow) % capacityFrames_;
        countFrames_ -= overflow;
        droppedFrames_ += overflow;
    }

    const std::size_t firstChunk = std::min(frameCount, capacityFrames_ - writeFrame_);
    std::memcpy(
        samples_.data() + writeFrame_ * 2,
        stereoInterleaved,
        firstChunk * 2 * sizeof(std::int16_t)
    );
    const std::size_t secondChunk = frameCount - firstChunk;
    if (secondChunk > 0) {
        std::memcpy(
            samples_.data(),
            stereoInterleaved + firstChunk * 2,
            secondChunk * 2 * sizeof(std::int16_t)
        );
    }

    writeFrame_ = (writeFrame_ + frameCount) % capacityFrames_;
    countFrames_ += frameCount;
}

std::size_t AudioRingBuffer::popFrames(std::int16_t* outStereoInterleaved, std::size_t maxFrames) {
    if (!outStereoInterleaved || maxFrames == 0) {
        return 0;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const std::size_t toRead = std::min(maxFrames, countFrames_);
    if (toRead == 0) {
        return 0;
    }

    const std::size_t firstChunk = std::min(toRead, capacityFrames_ - readFrame_);
    std::memcpy(
        outStereoInterleaved,
        samples_.data() + readFrame_ * 2,
        firstChunk * 2 * sizeof(std::int16_t)
    );
    const std::size_t secondChunk = toRead - firstChunk;
    if (secondChunk > 0) {
        std::memcpy(
            outStereoInterleaved + firstChunk * 2,
            samples_.data(),
            secondChunk * 2 * sizeof(std::int16_t)
        );
    }

    readFrame_ = (readFrame_ + toRead) % capacityFrames_;
    countFrames_ -= toRead;
    return toRead;
}

std::size_t AudioRingBuffer::availableFrames() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return countFrames_;
}

std::size_t AudioRingBuffer::capacityFrames() const noexcept {
    return capacityFrames_;
}

double AudioRingBuffer::fillRatio() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return capacityFrames_ > 0
        ? static_cast<double>(countFrames_) / static_cast<double>(capacityFrames_)
        : 0.0;
}

std::uint64_t AudioRingBuffer::droppedFrames() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return droppedFrames_;
}

void AudioRingBuffer::resetCapacity(std::size_t capacityFrames) {
    std::lock_guard<std::mutex> lock(mutex_);
    capacityFrames_ = std::max<std::size_t>(capacityFrames, 1024);
    samples_.assign(capacityFrames_ * 2, 0);
    readFrame_ = 0;
    writeFrame_ = 0;
    countFrames_ = 0;
    droppedFrames_ = 0;
}

void AudioRingBuffer::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    readFrame_ = 0;
    writeFrame_ = 0;
    countFrames_ = 0;
    droppedFrames_ = 0;
}

} // namespace retroblast::host
