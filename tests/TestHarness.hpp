#pragma once

#include <cstdlib>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace retroblast::test {

inline void require(bool condition, const std::string& message, const char* file, int line) {
    if (!condition) {
        std::ostringstream oss;
        oss << file << ":" << line << ": ASSERTION FAILED: " << message;
        throw std::runtime_error(oss.str());
    }
}

#define RB_REQUIRE(cond, msg) ::retroblast::test::require((cond), (msg), __FILE__, __LINE__)

inline int runTestSuite(const char* suiteName, void (*fn)()) {
    try {
        fn();
        std::cout << "[PASS] " << suiteName << '\n';
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] " << suiteName << ": " << ex.what() << '\n';
        return 1;
    }
}

} // namespace retroblast::test
