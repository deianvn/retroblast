#include "TestHarness.hpp"
#include "retroblast/frontend/StatusMessage.hpp"

using retroblast::frontend::StatusMessage;
using namespace std::chrono_literals;

void runAll() {
    StatusMessage message;
    const auto now = StatusMessage::Clock::time_point(10s);
    message.set("Saved", now);
    RB_REQUIRE(message.value(now + 4999ms) == "Saved", "Status remains visible before five seconds");
    RB_REQUIRE(message.value(now + 5s).empty(), "Status disappears exactly at five seconds");
    message.set("Saved", now + 4s);
    RB_REQUIRE(message.value(now + 8999ms) == "Saved" && message.value(now + 9s).empty(),
        "Showing the same message again restarts its lifetime");
    message.clear();
    RB_REQUIRE(message.value(now + 4s).empty(), "Clearing a status removes it immediately");
    message = "Connected";
    const std::string& visible = message;
    RB_REQUIRE(visible == "Connected", "Existing status assignment and text consumers retain their behavior");
}

int main() {
    return retroblast::test::runTestSuite("StatusMessageTests", &runAll);
}
