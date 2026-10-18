// The [no-discard] counters (platform/switch/no_discard_stats.hpp).
#include "no_discard_stats.hpp"
#include "test_support.hpp"

namespace {

using vcsnx_test::require;

void test_split_and_reset() {
    vcsnx::NoDiscardStats stats;
    stats.count_draw(false, true, 0u);
    stats.count_draw(false, true, 0u);
    stats.count_draw(true, true, 100u);
    stats.count_draw(true, false, 50u);
    stats.count_frame();
    stats.count_frame();
    const vcsnx::NoDiscardCounts c = stats.take();
    require(c.frames == 2u && c.test_off == 2u && c.proven == 1u && c.kept == 1u && c.scan_ns == 150u, "split");
    const vcsnx::NoDiscardCounts again = stats.take();
    require(again.frames == 0u && again.test_off == 0u && again.kept == 0u && again.scan_ns == 0u, "reset");
}

void test_report_per_frame() {
    const std::string line = vcsnx::no_discard_report({2u, 4u, 2u, 1u, 3000u});
    require(line == "[no-discard] frames=2 without=3.0 (off=2.0 proven=1.0) with=0.5 scan_us=1.5", line);
}

void test_report_without_frames() {
    const std::string line = vcsnx::no_discard_report({0u, 3u, 0u, 0u, 0u});
    require(line == "[no-discard] frames=0 without=3.0 (off=3.0 proven=0.0) with=0.0 scan_us=0.0", line);
}

} // namespace

int main() {
    return vcsnx_test::run({
        {"draws split by outcome, then reset", test_split_and_reset},
        {"report per frame", test_report_per_frame},
        {"report without frames", test_report_without_frames},
    });
}
