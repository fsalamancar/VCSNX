// A scripted controller for repeatable performance runs (VCSNX_PAD_SCRIPT): the same inputs at the same
// moments, on the Mac bench and on the Switch, with no one holding the controller.
#include "pad_script.hpp"
#include "test_support.hpp"

#include <string>

namespace {

vcsnx::PadScript parse(const std::string &text) {
    std::string error;
    auto script = vcsnx::PadScript::parse(text, &error);
    vcsnx_test::require(script.has_value(), "parse: " + error);
    return *script;
}

} // namespace

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"waits, then holds and releases buttons", [] {
             auto script = parse("# drive\nwait 1000\nhold ZR A\nwait 500\nrelease A\n");
             require(script.sample(0, false)->buttons == 0u, "nothing during the wait");
             require(script.sample(999, false)->buttons == 0u, "still waiting");
             require(script.sample(1000, false)->buttons == (vcsnx::kPadZR | vcsnx::kPadA), "both held");
             require(script.sample(1499, false)->buttons == (vcsnx::kPadZR | vcsnx::kPadA), "held through the wait");
             require(script.sample(1500, false)->buttons == vcsnx::kPadZR, "A released");
         }},
        {"a tap is a short press, then a short gap", [] {
             auto script = parse("tap B\nhold X\n");
             require(script.sample(0, false)->buttons == vcsnx::kPadB, "pressed");
             require(script.sample(vcsnx::kPadTapMs, false)->buttons == 0u, "released");
             require(script.sample(2 * vcsnx::kPadTapMs, false)->buttons == vcsnx::kPadX, "next step after the gap");
         }},
        {"sticks take -1..1 per axis", [] {
             auto script = parse("stick L 1 -1\nstick R -0.5 0\n");
             const auto pad = script.sample(0, false);
             require(pad->left_x == 32767 && pad->left_y == -32767, "left stick full right and up");
             require(pad->right_x == -16383 && pad->right_y == 0, "right stick half left");
             require(pad->connected, "a connected controller");
         }},
        {"wait-loading waits for VCSNX's loading screen to come and go", [] {
             auto script = parse("wait-loading\nhold A\n");
             require(script.sample(0, false)->buttons == 0u, "before the loading screen");
             require(script.sample(10, true)->buttons == 0u, "while it is up");
             require(script.sample(20, false)->buttons == vcsnx::kPadA, "once it is gone");
         }},
        {"quit ends the script and asks to close; then the real controller is used", [] {
             auto script = parse("wait 100\nquit\n");
             require(!script.quit_requested() && script.sample(0, false).has_value(), "running");
             require(!script.sample(100, false).has_value() && script.quit_requested(), "quit");
         }},
        {"each step is reported once as it starts", [] {
             auto script = parse("wait 100\nhold ZR\n");
             require(script.sample(0, false) && script.take_started_step() == std::string("wait 100"), "first");
             require(!script.take_started_step().has_value(), "only once");
             require(script.sample(100, false) && script.take_started_step() == std::string("hold ZR"), "second");
         }},
        {"mistakes are refused with their line", [] {
             std::string error;
             require(!vcsnx::PadScript::parse("hold Q\n", &error) && error.find("line 1") != std::string::npos, error);
             require(!vcsnx::PadScript::parse("wait\n", &error), "wait needs a time");
             require(!vcsnx::PadScript::parse("stick L 2 0\n", &error), "out of range");
             require(!vcsnx::PadScript::parse("jump\n", &error), "unknown command");
         }},
    });
}
