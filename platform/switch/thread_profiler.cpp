#include "thread_profiler.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <vector>

#if defined(__SWITCH__)
#include <switch.h>
#endif

namespace vcsnx {

std::string code_location(std::uint64_t address, std::span<const CodeRange> ranges) {
    char text[40];
    for (const CodeRange &range : ranges) {
        if (address >= range.base && address - range.base < range.size) {
            std::snprintf(text, sizeof text, "%c+0x%llx", range.tag,
                          static_cast<unsigned long long>(address - range.base));
            return text;
        }
    }
    std::snprintf(text, sizeof text, "0x%llx", static_cast<unsigned long long>(address));
    return text;
}

void ProfileTable::add(std::string_view thread, std::uint64_t pc, std::uint64_t lr) {
    auto it = threads_.find(thread);
    if (it == threads_.end()) it = threads_.emplace(std::string(thread), Thread{}).first;
    ++it->second.samples;
    ++it->second.counts[{pc, lr}];
}

void ProfileTable::add_stack(std::string_view thread, std::span<const std::uint64_t> frames) {
    auto it = stacks_.find(thread);
    if (it == stacks_.end()) it = stacks_.emplace(std::string(thread), Stacks{}).first;
    ++it->second.samples;
    ++it->second.counts[std::vector<std::uint64_t>(frames.begin(), frames.end())];
}

std::string ProfileTable::report(std::span<const CodeRange> ranges, std::size_t limit) const {
    std::string out;
    for (const auto &[name, thread] : threads_) {
        out += "thread " + name + " samples " + std::to_string(thread.samples) + "\n";
        std::vector<std::pair<std::uint64_t, std::pair<std::uint64_t, std::uint64_t>>> lines;
        lines.reserve(thread.counts.size());
        for (const auto &[where, count] : thread.counts) lines.emplace_back(count, where);
        const std::size_t keep = std::min(limit, lines.size());
        std::partial_sort(lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(keep), lines.end(),
                          [](const auto &a, const auto &b) { return a.first > b.first; });
        for (std::size_t i = 0; i < keep; ++i)
            out += std::to_string(lines[i].first) + " " + code_location(lines[i].second.first, ranges) + " " +
                   code_location(lines[i].second.second, ranges) + "\n";
    }
    for (const auto &[name, stacks] : stacks_) {
        out += "stacks " + name + " samples " + std::to_string(stacks.samples) + "\n";
        std::vector<std::pair<std::uint64_t, const std::vector<std::uint64_t> *>> lines;
        lines.reserve(stacks.counts.size());
        for (const auto &[frames, count] : stacks.counts) lines.emplace_back(count, &frames);
        const std::size_t keep = std::min(limit, lines.size());
        std::partial_sort(lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(keep), lines.end(),
                          [](const auto &a, const auto &b) { return a.first > b.first; });
        for (std::size_t i = 0; i < keep; ++i) {
            out += std::to_string(lines[i].first);
            for (const std::uint64_t frame : *lines[i].second) out += " " + code_location(frame, ranges);
            out += "\n";
        }
    }
    return out;
}

#if defined(__SWITCH__)
namespace {

struct Profiler {
    std::mutex mutex;
    std::vector<std::pair<std::string, Handle>> threads;
    ProfileTable table;
    std::string path;
    CodeRange module{'g', 0u, 0u};
    Thread sampler{};
    bool running{};
};

Profiler &profiler() {
    static Profiler p;
    return p;
}

// The kernel waits a sampled thread can be caught in: libnx's svc stubs, a few instructions each.
const std::uint64_t kWaitStubs[] = {
    reinterpret_cast<std::uint64_t>(&svcSleepThread),
    reinterpret_cast<std::uint64_t>(&svcWaitSynchronization),
    reinterpret_cast<std::uint64_t>(&svcWaitProcessWideKeyAtomic),
    reinterpret_cast<std::uint64_t>(&svcSendSyncRequest),
    reinterpret_cast<std::uint64_t>(&svcArbitrateLock),
};

bool in_kernel_wait(std::uint64_t pc) {
    for (const std::uint64_t stub : kWaitStubs)
        if (pc >= stub && pc - stub < 0x40u) return true;
    return false;
}

bool readable(std::uint64_t address, std::size_t bytes) {
    MemoryInfo info{};
    u32 page = 0;
    if (R_FAILED(svcQueryMemory(&info, &page, address))) return false;
    return (info.perm & Perm_R) != 0u && address + bytes <= info.addr + info.size;
}

// The paused thread's stack, innermost first: pc, return address, then the frame records' return addresses.
std::size_t walk_frames(const ThreadContext &context, std::uint64_t *out, std::size_t max) {
    std::size_t count = 0;
    out[count++] = context.pc.x;
    if (count < max) out[count++] = context.lr;
    std::uint64_t fp = context.fp;
    while (count < max && fp != 0u && (fp & 0xFu) == 0u && readable(fp, 16u)) {
        const auto *record = reinterpret_cast<const std::uint64_t *>(fp);
        out[count++] = record[1];
        if (record[0] <= fp) break;
        fp = record[0];
    }
    return count;
}

CodeRange runtime_range() {
    MemoryInfo info{};
    u32 page = 0;
    if (R_FAILED(svcQueryMemory(&info, &page, reinterpret_cast<u64>(&runtime_range)))) return {'r', 0u, 0u};
    return {'r', info.addr, info.size};
}

void write_report(Profiler &p, const CodeRange &runtime) {
    std::string text;
    std::string path;
    {
        std::lock_guard lock(p.mutex);
        const CodeRange ranges[] = {runtime, p.module};
        char header[96];
        std::snprintf(header, sizeof header, "runtime 0x%llx module 0x%llx\n",
                      static_cast<unsigned long long>(runtime.base), static_cast<unsigned long long>(p.module.base));
        text = header + p.table.report(ranges, kProfileLinesPerThread);
        path = p.path;
    }
    if (std::FILE *file = std::fopen(path.c_str(), "w")) {
        std::fwrite(text.data(), 1, text.size(), file);
        std::fclose(file);
    }
}

void sampler_main(void *) {
    Profiler &p = profiler();
    const CodeRange runtime = runtime_range();
    u64 last_write = armGetSystemTick();
    const u64 write_ticks = armNsToTicks(static_cast<u64>(kProfileWriteSeconds) * 1'000'000'000ull);
    std::vector<std::pair<std::string, Handle>> threads;
    for (;;) {
        svcSleepThread(static_cast<s64>(kProfileIntervalUs) * 1000);
        {
            std::lock_guard lock(p.mutex);
            threads = p.threads;
        }
        for (const auto &[name, handle] : threads) {
            if (R_FAILED(svcSetThreadActivity(handle, ThreadActivity_Paused))) continue;
            ThreadContext context{};
            const Result got = svcGetThreadContext3(&context, handle);
            std::uint64_t frames[kProfileStackFrames]{};
            std::size_t frame_count = 0;
            // The stack is read while the thread stays paused.
            if (R_SUCCEEDED(got) && in_kernel_wait(context.pc.x))
                frame_count = walk_frames(context, frames, kProfileStackFrames);
            svcSetThreadActivity(handle, ThreadActivity_Runnable);
            if (R_FAILED(got)) continue;
            std::lock_guard lock(p.mutex);
            p.table.add(name, context.pc.x, context.lr);
            if (frame_count > 0) p.table.add_stack(name, std::span<const std::uint64_t>(frames, frame_count));
        }
        if (armGetSystemTick() - last_write >= write_ticks) {
            write_report(p, runtime);
            last_write = armGetSystemTick();
        }
    }
}

bool enabled() {
    const char *value = std::getenv("VCSNX_PROFILE");
    return value != nullptr && *value != '\0' && *value != '0';
}

} // namespace

void thread_profiler_set_context(const char *data_dir, std::uint64_t module_base, std::uint64_t module_size) noexcept {
    Profiler &p = profiler();
    std::lock_guard lock(p.mutex);
    p.path = std::string(data_dir) + "/vcsnx_profile.txt";
    p.module = {'g', module_base, module_size};
}

void thread_profiler_add_current(const char *name) noexcept {
    if (!enabled()) return;
    Profiler &p = profiler();
    std::lock_guard lock(p.mutex);
    p.threads.emplace_back(name, threadGetCurHandle());
}

void thread_profiler_start() noexcept {
    if (!enabled()) return;
    Profiler &p = profiler();
    {
        std::lock_guard lock(p.mutex);
        if (p.running || p.path.empty()) return;
        p.threads.emplace_back("main", envGetMainThreadHandle());
    }
    // Core 0 beside the main thread, above it and the audio thread (0x2B) so the samples keep their pace; each
    // tick is a few microseconds.
    if (R_FAILED(threadCreate(&p.sampler, sampler_main, nullptr, nullptr, 64 * 1024, 0x2A, 0)) ||
        R_FAILED(threadStart(&p.sampler))) {
        std::fprintf(stderr, "[profile] the sampler thread did not start\n");
        return;
    }
    p.running = true;
    std::fprintf(stderr, "[profile] sampling every %u us, written to %s every %u s\n", kProfileIntervalUs,
                 p.path.c_str(), kProfileWriteSeconds);
}
#else
void thread_profiler_set_context(const char *, std::uint64_t, std::uint64_t) noexcept {}
void thread_profiler_add_current(const char *) noexcept {}
void thread_profiler_start() noexcept {}
#endif

} // namespace vcsnx
