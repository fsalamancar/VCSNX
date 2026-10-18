#pragma once
// How many draws took psp_ge.frag without its discard, and what the vertex scans cost
// (docs/superpowers/specs/2026-10-17-no-discard-design.md §3.4). Counted on the GE worker, reported by the render
// thread every 10 s.

#include <atomic>
#include <cstdint>
#include <string>

namespace vcsnx {

struct NoDiscardCounts {
    std::uint64_t frames{};
    std::uint64_t test_off{};  // without discard: alpha test off
    std::uint64_t proven{};    // without discard: alpha test on, proven never to fail
    std::uint64_t kept{};      // with discard
    std::uint64_t scan_ns{};   // time spent in the vertex scans
};

class NoDiscardStats {
public:
    void count_draw(bool test_enabled, bool no_discard, std::uint64_t scan_ns) noexcept;
    void count_frame() noexcept;
    // The counts since the last call; they start again from zero.
    [[nodiscard]] NoDiscardCounts take() noexcept;

private:
    std::atomic<std::uint64_t> frames_{0u};
    std::atomic<std::uint64_t> test_off_{0u};
    std::atomic<std::uint64_t> proven_{0u};
    std::atomic<std::uint64_t> kept_{0u};
    std::atomic<std::uint64_t> scan_ns_{0u};
};

// "[no-discard] frames=N without=X (off=A proven=B) with=K scan_us=S": draws and microseconds per frame (totals when
// no frame was counted), one decimal.
[[nodiscard]] std::string no_discard_report(const NoDiscardCounts &counts);

} // namespace vcsnx
