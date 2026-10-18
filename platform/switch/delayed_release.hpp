#pragma once
// Texture entries replaced by their HD copy or evicted while frames are still being finished (ge_gpu_backend_vulkan.cpp,
// 2026-10-14). With the render thread, the frame the GE worker is filling may already draw with an entry when the
// render thread swaps it out; destroying it on the next finish crashed in nvk_bind_descriptor_sets on the Switch.
// An entry is destroyed only after `finishes` more finishes: by then the frame that may hold it has been recorded and
// the GPU has completed it (the render thread waits for the GPU's previous frame before each finish).

#include <cstddef>
#include <deque>
#include <utility>

namespace vcsnx {

template <typename Entry>
class DelayedRelease {
public:
    explicit DelayedRelease(std::size_t finishes) : finishes_(finishes) {}

    void retire(Entry entry) { pending_.push_back({ticks_, std::move(entry)}); }
    // Once per finish: releases the entries retired at least `finishes` finishes ago.
    template <typename Release>
    void tick(Release &&release) {
        ++ticks_;
        while (!pending_.empty() && ticks_ - pending_.front().first >= finishes_) {
            release(pending_.front().second);
            pending_.pop_front();
        }
    }
    template <typename Release>
    void release_all(Release &&release) {
        for (auto &entry : pending_) release(entry.second);
        pending_.clear();
    }
    [[nodiscard]] std::size_t size() const noexcept { return pending_.size(); }

private:
    std::size_t finishes_;
    std::size_t ticks_{};
    std::deque<std::pair<std::size_t, Entry>> pending_;
};

} // namespace vcsnx
