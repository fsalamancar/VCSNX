#include "pad_script.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace vcsnx {
namespace {

std::optional<std::uint32_t> button_named(std::string_view name) {
    struct Entry {
        std::string_view name;
        std::uint32_t bit;
    };
    static constexpr Entry kButtons[] = {
        {"A", kPadA},         {"B", kPadB},           {"X", kPadX},       {"Y", kPadY},
        {"L", kPadL},         {"R", kPadR},           {"ZL", kPadZL},     {"ZR", kPadZR},
        {"PLUS", kPadPlus},   {"MINUS", kPadMinus},   {"UP", kPadUp},     {"DOWN", kPadDown},
        {"LEFT", kPadLeft},   {"RIGHT", kPadRight},   {"LSTICK", kPadStickL}, {"RSTICK", kPadStickR},
    };
    for (const Entry &entry : kButtons)
        if (entry.name == name) return entry.bit;
    return std::nullopt;
}

std::optional<std::int16_t> axis(const std::string &word) {
    char *end = nullptr;
    const double value = std::strtod(word.c_str(), &end);
    if (end == word.c_str() || *end != '\0' || !(value >= -1.0 && value <= 1.0)) return std::nullopt;
    return static_cast<std::int16_t>(std::trunc(value * 32767.0));
}

} // namespace

std::optional<PadScript> PadScript::parse(std::string_view text, std::string *error) {
    PadScript script;
    std::istringstream lines{std::string(text)};
    std::string line;
    int number = 0;
    const auto fail = [&](const std::string &why) {
        if (error != nullptr) *error = "line " + std::to_string(number) + ": " + why + " (" + line + ")";
        return std::nullopt;
    };
    while (std::getline(lines, line)) {
        ++number;
        if (const auto hash = line.find('#'); hash != std::string::npos) line.erase(hash);
        std::istringstream words(line);
        std::vector<std::string> word;
        for (std::string w; words >> w;) word.push_back(w);
        if (word.empty()) continue;
        const std::string &command = word[0];
        std::string shown;
        for (const std::string &w : word) shown += (shown.empty() ? "" : " ") + w;
        Step step;
        step.text = shown;
        if (command == "wait" && word.size() == 2) {
            char *end = nullptr;
            const long long ms = std::strtoll(word[1].c_str(), &end, 10);
            if (*end != '\0' || ms < 0) return fail("wait takes milliseconds");
            step.kind = Kind::Wait;
            step.ms = ms;
        } else if (command == "wait") {
            return fail("wait takes milliseconds");
        } else if (command == "wait-loading" && word.size() == 1) {
            step.kind = Kind::WaitLoading;
        } else if ((command == "hold" || command == "release" || command == "tap") && word.size() >= 2) {
            for (std::size_t i = 1; i < word.size(); ++i) {
                const auto bit = button_named(word[i]);
                if (!bit) return fail("unknown button " + word[i]);
                step.buttons |= *bit;
            }
            if (command == "tap") {
                if (word.size() != 2) return fail("tap takes one button");
                step.kind = Kind::Hold;
                script.steps_.push_back(step);
                script.steps_.push_back(Step{Kind::Wait, kPadTapMs, 0u, false, 0, 0, {}});
                script.steps_.push_back(Step{Kind::Release, 0, step.buttons, false, 0, 0, {}});
                script.steps_.push_back(Step{Kind::Wait, kPadTapMs, 0u, false, 0, 0, {}});
                continue;
            }
            step.kind = command == "hold" ? Kind::Hold : Kind::Release;
        } else if (command == "stick" && word.size() == 4 && (word[1] == "L" || word[1] == "R")) {
            const auto x = axis(word[2]);
            const auto y = axis(word[3]);
            if (!x || !y) return fail("stick axes go from -1 to 1");
            step.kind = Kind::Stick;
            step.right_stick = word[1] == "R";
            step.x = *x;
            step.y = *y;
        } else if (command == "quit" && word.size() == 1) {
            step.kind = Kind::Quit;
        } else {
            return fail("unknown command");
        }
        script.steps_.push_back(step);
    }
    return script;
}

std::optional<PadSample> PadScript::sample(long long now_ms, bool loading) {
    if (quit_) return std::nullopt;
    pad_.connected = true;
    while (next_ < steps_.size()) {
        Step &step = steps_[next_];
        if (!step_running_) {
            step_running_ = true;
            step_since_ms_ = now_ms;
            loading_seen_ = false;
            if (!step.text.empty()) started_steps_.push_back(step.text);
        }
        bool done = true;
        switch (step.kind) {
        case Kind::Wait:
            done = now_ms - step_since_ms_ >= step.ms;
            break;
        case Kind::WaitLoading:
            if (loading) loading_seen_ = true;
            done = loading_seen_ && !loading;
            break;
        case Kind::Hold:
            pad_.buttons |= step.buttons;
            break;
        case Kind::Release:
            pad_.buttons &= ~step.buttons;
            break;
        case Kind::Stick:
            (step.right_stick ? pad_.right_x : pad_.left_x) = step.x;
            (step.right_stick ? pad_.right_y : pad_.left_y) = step.y;
            break;
        case Kind::Quit:
            quit_ = true;
            return std::nullopt;
        }
        if (!done) return pad_;
        step_running_ = false;
        ++next_;
    }
    return pad_;
}

std::optional<std::string> PadScript::take_started_step() {
    if (started_steps_.empty()) return std::nullopt;
    std::string text = std::move(started_steps_.front());
    started_steps_.pop_front();
    return text;
}

PadScript *pad_script() {
    static PadScript *const script = []() -> PadScript * {
        const char *path = std::getenv("VCSNX_PAD_SCRIPT");
        if (path == nullptr || *path == '\0') return nullptr;
        std::ifstream file(path);
        if (!file) {
            std::fprintf(stderr, "[pad-script] cannot open %s\n", path);
            return nullptr;
        }
        std::stringstream text;
        text << file.rdbuf();
        std::string error;
        auto parsed = PadScript::parse(text.str(), &error);
        if (!parsed) {
            std::fprintf(stderr, "[pad-script] %s: %s\n", path, error.c_str());
            return nullptr;
        }
        std::fprintf(stderr, "[pad-script] %s\n", path);
        return new PadScript(std::move(*parsed));  // lives as long as the process
    }();
    return script;
}

} // namespace vcsnx
