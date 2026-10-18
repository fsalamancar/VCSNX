#pragma once
// A sampling profiler for the Switch (VCSNX_PROFILE=1 in vcsnx_env.txt, 2026-10-14). Every kProfileIntervalUs a
// sampler thread pauses each registered thread for a moment, reads its PC and return address, and lets it go
// (as main_watchdog.cpp does). Every kProfileWriteSeconds the counts go to vcsnx_profile.txt, module-relative
// ("r+0x..." the runtime, "g+0x..." vcs_game.so), for tools/profile_report.py to name from the build's ELF files.
// It answers where the game thread and the GE worker spend their time on the console itself; the Mac's split is
// different (another CPU, MoltenVK, slow thread_local).

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vcsnx {

inline constexpr unsigned kProfileIntervalUs = 2000;
inline constexpr unsigned kProfileWriteSeconds = 30;
inline constexpr std::size_t kProfileLinesPerThread = 20000;  // 4000 cut 31% of the game thread (flat game code)
// A thread caught in a kernel wait (sleep, wait for objects or a condition, IPC) also has its call stack kept, this
// many frames: PC and return address only said "nanosleep" and "waitObjects" (2026-10-14).
inline constexpr std::size_t kProfileStackFrames = 8;

struct CodeRange {
    char tag{};
    std::uint64_t base{};
    std::uint64_t size{};
};

// "r+0x10" inside a range tagged 'r', else the plain address.
[[nodiscard]] std::string code_location(std::uint64_t address, std::span<const CodeRange> ranges);

// Sample counts per thread and (pc, return address).
class ProfileTable {
public:
    void add(std::string_view thread, std::uint64_t pc, std::uint64_t lr);
    // A sample's call stack, innermost first (pc, return address, then the callers' return addresses).
    void add_stack(std::string_view thread, std::span<const std::uint64_t> frames);
    // Per thread: "thread <name> samples <n>", then up to `limit` lines "<count> <pc> <lr>", the most frequent first;
    // then per thread with stacks: "stacks <name> samples <n>" and up to `limit` lines "<count> <frame>...".
    [[nodiscard]] std::string report(std::span<const CodeRange> ranges, std::size_t limit) const;

private:
    struct Thread {
        std::uint64_t samples{};
        std::map<std::pair<std::uint64_t, std::uint64_t>, std::uint64_t> counts;
    };
    std::map<std::string, Thread, std::less<>> threads_;
    struct Stacks {
        std::uint64_t samples{};
        std::map<std::vector<std::uint64_t>, std::uint64_t> counts;
    };
    std::map<std::string, Stacks, std::less<>> stacks_;
};

// Where vcsnx_profile.txt goes and where vcs_game.so is (nx_startup.cpp); the runtime's range is found itself.
void thread_profiler_set_context(const char *data_dir, std::uint64_t module_base, std::uint64_t module_size) noexcept;
// The calling thread is sampled from now on, under `name` (threads.cpp: the game thread and the GE worker).
void thread_profiler_add_current(const char *name) noexcept;
// Starts the sampler if VCSNX_PROFILE is set (with the main thread registered). No-op off the Switch.
void thread_profiler_start() noexcept;

} // namespace vcsnx
