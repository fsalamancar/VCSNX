#pragma once
// The Switch's clocks in the boot log (2026-10-14): what the CPU, the GPU and the memory ran at, handheld or docked,
// read every 2 s and logged when they change. Switch session K: the GPU is the whole limit of the frame, and its clock
// decides how long a frame takes. Only read here; the CPU boost (cpu_clock.hpp) is the only clock VCSNX sets.

#include <cstdint>
#include <optional>
#include <string>

namespace vcsnx {

struct ClockRates {
    std::uint32_t cpu_hz{};
    std::uint32_t gpu_hz{};
    std::uint32_t emc_hz{};  // memory
    int mode{-1};            // appletGetOperationMode(): 0 handheld, 1 docked, -1 unknown
};

class ClockRatesLog {
public:
    // "[vcsnx-clock] t=Nms cpu=.. gpu=.. emc=.. MHz mode=handheld|docked|unknown" for the first reading and each
    // change; nothing when the rates are the same.
    [[nodiscard]] std::optional<std::string> note(const ClockRates &rates, long long now_ms);

private:
    std::optional<ClockRates> last_;
};

// Switch: reads the clocks and logs them when they changed (the 2 s status heartbeat). No-op elsewhere.
void log_clock_rates() noexcept;

} // namespace vcsnx
