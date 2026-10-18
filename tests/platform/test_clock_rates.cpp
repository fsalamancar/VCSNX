// The Switch's clocks in the boot log (platform/switch/clock_rates.hpp): one line at startup and one each time they
// change, to know what GPU clock the frames ran at (Switch session K, 2026-10-14: the GPU is the whole limit).
#include "clock_rates.hpp"
#include "test_support.hpp"

#include <string>

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"the first reading and every change are logged, the same rates are not", [] {
             vcsnx::ClockRatesLog log;
             const vcsnx::ClockRates handheld{1'020'000'000u, 384'000'000u, 1'331'200'000u, 0};
             const auto first = log.note(handheld, 1500);
             require(first && *first == "[vcsnx-clock] t=1500ms cpu=1020.0 gpu=384.0 emc=1331.2 MHz mode=handheld",
                     "got: " + first.value_or(""));
             require(!log.note(handheld, 3500).has_value(), "unchanged");
             const vcsnx::ClockRates docked{1'020'000'000u, 768'000'000u, 1'600'000'000u, 1};
             const auto change = log.note(docked, 5500);
             require(change && *change == "[vcsnx-clock] t=5500ms cpu=1020.0 gpu=768.0 emc=1600.0 MHz mode=docked",
                     "got: " + change.value_or(""));
         }},
        {"an unreadable clock shows as 0", [] {
             vcsnx::ClockRatesLog log;
             const auto line = log.note({0u, 0u, 0u, -1}, 0);
             require(line && *line == "[vcsnx-clock] t=0ms cpu=0.0 gpu=0.0 emc=0.0 MHz mode=unknown", "got: " + line.value_or(""));
         }},
    });
}
