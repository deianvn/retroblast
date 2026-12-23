#pragma once

#include <chrono>
#include <string>
#include <utility>

namespace retroblast::frontend {

class StatusMessage {
public:
    using Clock = std::chrono::steady_clock;

    void set(std::string message, Clock::time_point now = Clock::now()) {
        message_ = std::move(message);
        expiresAt_ = now + std::chrono::seconds(5);
    }

    StatusMessage& operator=(std::string message) {
        set(std::move(message));
        return *this;
    }

    const std::string& value(Clock::time_point now = Clock::now()) const {
        static const std::string empty;
        return now < expiresAt_ ? message_ : empty;
    }

    operator const std::string&() const { return value(); }
    bool empty() const { return value().empty(); }
    void clear() { message_.clear(); }

private:
    std::string message_;
    Clock::time_point expiresAt_ {};
};

} // namespace retroblast::frontend
