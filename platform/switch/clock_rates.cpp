#include "clock_rates.hpp"

#include <cstdio>

#if defined(__SWITCH__)
#include <switch.h>

#include "trace_clock.hpp"
#endif

namespace vcsnx {

std::optional<std::string> ClockRatesLog::note(const ClockRates &rates, long long now_ms) {
    if (last_ && last_->cpu_hz == rates.cpu_hz && last_->gpu_hz == rates.gpu_hz && last_->emc_hz == rates.emc_hz &&
        last_->mode == rates.mode)
        return std::nullopt;
    last_ = rates;
    const auto mhz = [](std::uint32_t hz) { return static_cast<double>(hz) / 1'000'000.0; };
    const char *mode = rates.mode == 0 ? "handheld" : rates.mode == 1 ? "docked" : "unknown";
    char line[160];
    std::snprintf(line, sizeof(line), "[vcsnx-clock] t=%lldms cpu=%.1f gpu=%.1f emc=%.1f MHz mode=%s", now_ms,
                  mhz(rates.cpu_hz), mhz(rates.gpu_hz), mhz(rates.emc_hz), mode);
    return std::string(line);
}

#if defined(__SWITCH__)
namespace {

// Read-only sessions, opened once (clkrst since 8.0.0, pcv before).
class ClockReader {
public:
    ClockReader() {
        use_clkrst_ = hosversionAtLeast(8, 0, 0);
        if (use_clkrst_) {
            open_ = R_SUCCEEDED(clkrstInitialize());
            if (open_) {
                cpu_open_ = R_SUCCEEDED(clkrstOpenSession(&cpu_, PcvModuleId_CpuBus, 3));
                gpu_open_ = R_SUCCEEDED(clkrstOpenSession(&gpu_, PcvModuleId_GPU, 3));
                emc_open_ = R_SUCCEEDED(clkrstOpenSession(&emc_, PcvModuleId_EMC, 3));
            }
        } else {
            open_ = R_SUCCEEDED(pcvInitialize());
        }
    }
    ~ClockReader() {
        if (!open_) return;
        if (use_clkrst_) {
            if (cpu_open_) clkrstCloseSession(&cpu_);
            if (gpu_open_) clkrstCloseSession(&gpu_);
            if (emc_open_) clkrstCloseSession(&emc_);
            clkrstExit();
        } else {
            pcvExit();
        }
    }
    ClockReader(const ClockReader &) = delete;
    ClockReader &operator=(const ClockReader &) = delete;

    ClockRates read() noexcept {
        ClockRates rates;
        rates.mode = static_cast<int>(appletGetOperationMode());
        if (!open_) return rates;
        if (use_clkrst_) {
            rates.cpu_hz = rate(cpu_open_, cpu_);
            rates.gpu_hz = rate(gpu_open_, gpu_);
            rates.emc_hz = rate(emc_open_, emc_);
        } else {
            rates.cpu_hz = rate(PcvModule_CpuBus);
            rates.gpu_hz = rate(PcvModule_GPU);
            rates.emc_hz = rate(PcvModule_EMC);
        }
        return rates;
    }

private:
    static std::uint32_t rate(bool open, ClkrstSession &session) noexcept {
        u32 hz = 0;
        return open && R_SUCCEEDED(clkrstGetClockRate(&session, &hz)) ? hz : 0u;
    }
    static std::uint32_t rate(PcvModule module) noexcept {
        u32 hz = 0;
        return R_SUCCEEDED(pcvGetClockRate(module, &hz)) ? hz : 0u;
    }

    bool use_clkrst_{};
    bool open_{};
    bool cpu_open_{}, gpu_open_{}, emc_open_{};
    ClkrstSession cpu_{}, gpu_{}, emc_{};
};

} // namespace

void log_clock_rates() noexcept {
    static ClockReader reader;
    static ClockRatesLog log;
    if (const auto line = log.note(reader.read(), vcsnx::trace_ms())) std::fprintf(stderr, "%s\n", line->c_str());
}
#else
void log_clock_rates() noexcept {}
#endif

} // namespace vcsnx
