// The Switch's sampling profiler (VCSNX_PROFILE): samples of each thread's PC and return address, counted and
// written module-relative so tools/profile_report.py can name the functions from the build's ELF files.
#include "thread_profiler.hpp"
#include "test_support.hpp"

#include <string>
#include <vector>

namespace {

const std::vector<vcsnx::CodeRange> kRanges{{'r', 0x1000000u, 0x200000u}, {'g', 0x9000000u, 0x100000u}};

} // namespace

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"addresses are written relative to the runtime or the game module", [] {
             require(vcsnx::code_location(0x1000010u, kRanges) == "r+0x10", vcsnx::code_location(0x1000010u, kRanges));
             require(vcsnx::code_location(0x9000abcu, kRanges) == "g+0xabc", "the game module");
             require(vcsnx::code_location(0x5u, kRanges) == "0x5", "elsewhere (system, libraries)");
             require(vcsnx::code_location(0x1200000u, kRanges) == "0x1200000", "one past the runtime's end");
         }},
        {"samples are counted per thread, the most frequent first", [] {
             vcsnx::ProfileTable table;
             for (int i = 0; i < 3; ++i) table.add("ge", 0x1000020u, 0x1000100u);
             table.add("ge", 0x9000010u, 0x9000040u);
             table.add("guest", 0x9000010u, 0x9000040u);
             const std::string report = table.report(kRanges, 10u);
             const auto ge = report.find("thread ge samples 4");
             const auto first = report.find("3 r+0x20 r+0x100");
             const auto second = report.find("1 g+0x10 g+0x40");
             require(ge != std::string::npos && first != std::string::npos && second != std::string::npos, report);
             require(ge < first && first < second, "ordered: " + report);
             require(report.find("thread guest samples 1") != std::string::npos, report);
         }},
        {"each thread keeps only its most frequent lines", [] {
             vcsnx::ProfileTable table;
             for (std::uint64_t pc = 0; pc < 50u; ++pc)
                 for (std::uint64_t n = 0; n <= pc; ++n) table.add("guest", 0x1000000u + pc * 4u, 0u);
             const std::string report = table.report(kRanges, 5u);
             require(report.find("r+0xc4 ") != std::string::npos, "the busiest (pc 49) is kept");
             require(report.find("r+0x0 ") == std::string::npos, "the rarest is dropped");
             require(report.find("thread guest samples 1275") != std::string::npos, "the total counts every sample");
         }},
        {"wait stacks are counted per thread, written under their own heading", [] {
             // Switch 2026-10-14: the game thread slept or waited a third of its time inside its own frame; PC and
             // return address only said "nanosleep" and "waitObjects".
             vcsnx::ProfileTable table;
             const std::vector<std::uint64_t> stack{0x1000010u, 0x1000200u, 0x9000300u};
             table.add_stack("guest", stack);
             table.add_stack("guest", stack);
             table.add_stack("guest", std::vector<std::uint64_t>{0x1000010u});
             const std::string report = table.report(kRanges, 10u);
             require(report.find("stacks guest samples 3") != std::string::npos, report);
             require(report.find("2 r+0x10 r+0x200 g+0x300") != std::string::npos, report);
             require(report.find("1 r+0x10\n") != std::string::npos, report);
         }},
    });
}
