#pragma once
// A scripted controller for repeatable performance runs (VCSNX_PAD_SCRIPT=<file>, 2026-10-14): the same
// inputs at the same moments on the Mac bench and on the Switch, so two builds can be compared on the same
// drive. One command per line, '#' starts a comment:
//   wait <ms>                       do nothing for that long
//   wait-loading                    until VCSNX's loading screen has come up and gone down
//   hold <button...> / release <button...>
//   tap <button>                    pressed for kPadTapMs, then kPadTapMs released
//   stick L|R <x> <y>               -1..1 each, y down as on the controller (up = -1)
//   quit                            close VCSNX
// Buttons: A B X Y L R ZL ZR PLUS MINUS UP DOWN LEFT RIGHT LSTICK RSTICK.

#include "pad_mapping.hpp"

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vcsnx {

inline constexpr long long kPadTapMs = 120;  // two pad polls of a 30 fps game

class PadScript {
public:
    // The script, or nullopt with "line N: ..." in *error.
    [[nodiscard]] static std::optional<PadScript> parse(std::string_view text, std::string *error);

    // The controller at now_ms (the first call starts the script); `loading` = VCSNX's loading screen is
    // up. Nullopt once the script has ended: the real controller is used again.
    [[nodiscard]] std::optional<PadSample> sample(long long now_ms, bool loading);
    [[nodiscard]] bool quit_requested() const noexcept { return quit_; }
    // The text of each step as it starts, oldest first (for the log, so perf.log windows can be matched to
    // the script).
    [[nodiscard]] std::optional<std::string> take_started_step();

private:
    enum class Kind { Wait, WaitLoading, Hold, Release, Stick, Quit };
    struct Step {
        Kind kind{};
        long long ms{};
        std::uint32_t buttons{};
        bool right_stick{};
        std::int16_t x{}, y{};
        std::string text;  // empty for the inner steps of a tap
    };

    std::vector<Step> steps_;
    std::size_t next_{};
    long long step_since_ms_{};
    bool step_running_{};
    bool loading_seen_{};
    bool quit_{};
    PadSample pad_{};
    std::deque<std::string> started_steps_;
};

// The script named by VCSNX_PAD_SCRIPT (read once; nullptr without one or when it does not parse, which is
// logged).
PadScript *pad_script();

} // namespace vcsnx
