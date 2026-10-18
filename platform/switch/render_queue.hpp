#pragma once
// The frames the game thread hands to the render thread (ge_gpu_backend_vulkan.cpp, 2026-10-14). On the Switch the
// game thread spent 11-17 ms of every heavy frame finishing it (waiting for the GPU's previous frame, copying the
// vertices out, recording ~900 draws, submitting) before running the next one. Now it queues the frame and goes on;
// a render thread on core 0 finishes it. The game thread waits only when the queue is full, and does so before it
// takes the backend's lock, which the render thread needs.

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>
#include <utility>

namespace vcsnx {

template <typename Frame>
class RenderQueue {
public:
    explicit RenderQueue(std::size_t capacity) : capacity_(capacity) {}

    // The game thread: queues a frame; false when the queue is full or stopped.
    bool try_push(Frame frame) {
        {
            std::lock_guard lock(mutex_);
            if (stopped_ || frames_.size() >= capacity_) return false;
            frames_.push_back(std::move(frame));
        }
        changed_.notify_all();
        return true;
    }
    // The game thread, before it takes the backend's lock: until a frame fits.
    void wait_for_room() {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return stopped_ || frames_.size() < capacity_; });
    }
    // The render thread: the next frame (it is then working until done()); false once stopped and empty.
    bool pop(Frame &frame) {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return stopped_ || !frames_.empty(); });
        if (frames_.empty()) return false;
        frame = std::move(frames_.front());
        frames_.pop_front();
        working_ = true;
        lock.unlock();
        changed_.notify_all();
        return true;
    }
    // The render thread: the frame from pop() is finished.
    void done() {
        {
            std::lock_guard lock(mutex_);
            working_ = false;
        }
        changed_.notify_all();
    }
    // The render thread: no frame waits (and the queue still runs), so it may collect the GPU's frame in the meantime.
    [[nodiscard]] bool nothing_queued() const {
        std::lock_guard lock(mutex_);
        return frames_.empty() && !stopped_;
    }
    // Nothing queued and nothing being worked on.
    [[nodiscard]] bool idle() const {
        std::lock_guard lock(mutex_);
        return frames_.empty() && !working_;
    }
    // The render thread: a frame came back from the GPU; the game thread takes it once per vblank.
    void note_produced() {
        std::lock_guard lock(mutex_);
        ++produced_;
    }
    [[nodiscard]] bool take_produced() {
        std::lock_guard lock(mutex_);
        const bool any = produced_ != seen_;
        seen_ = produced_;
        return any;
    }
    void stop() {
        {
            std::lock_guard lock(mutex_);
            stopped_ = true;
        }
        changed_.notify_all();
    }

private:
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<Frame> frames_;
    std::size_t capacity_;
    bool working_{};
    bool stopped_{};
    unsigned long long produced_{};
    unsigned long long seen_{};
};

} // namespace vcsnx
