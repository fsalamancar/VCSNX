// The [no-discard] counters (no_discard_stats.hpp).
#include "no_discard_stats.hpp"

#include <cstdio>

namespace vcsnx {

void NoDiscardStats::count_draw(bool test_enabled, bool no_discard, std::uint64_t scan_ns) noexcept {
    if (!no_discard) kept_.fetch_add(1u, std::memory_order_relaxed);
    else if (test_enabled) proven_.fetch_add(1u, std::memory_order_relaxed);
    else test_off_.fetch_add(1u, std::memory_order_relaxed);
    if (scan_ns != 0u) scan_ns_.fetch_add(scan_ns, std::memory_order_relaxed);
}

void NoDiscardStats::count_frame() noexcept { frames_.fetch_add(1u, std::memory_order_relaxed); }

NoDiscardCounts NoDiscardStats::take() noexcept {
    NoDiscardCounts c;
    c.frames = frames_.exchange(0u, std::memory_order_relaxed);
    c.test_off = test_off_.exchange(0u, std::memory_order_relaxed);
    c.proven = proven_.exchange(0u, std::memory_order_relaxed);
    c.kept = kept_.exchange(0u, std::memory_order_relaxed);
    c.scan_ns = scan_ns_.exchange(0u, std::memory_order_relaxed);
    return c;
}

std::string no_discard_report(const NoDiscardCounts &c) {
    const double per = c.frames == 0u ? 1.0 : static_cast<double>(c.frames);
    char line[192];
    std::snprintf(line, sizeof(line),
                  "[no-discard] frames=%llu without=%.1f (off=%.1f proven=%.1f) with=%.1f scan_us=%.1f",
                  static_cast<unsigned long long>(c.frames), static_cast<double>(c.test_off + c.proven) / per,
                  static_cast<double>(c.test_off) / per, static_cast<double>(c.proven) / per,
                  static_cast<double>(c.kept) / per, static_cast<double>(c.scan_ns) / 1000.0 / per);
    return line;
}

} // namespace vcsnx
