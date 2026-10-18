// The frames the game thread hands to the render thread (platform/switch/render_queue.hpp): the game thread queues a
// frame and goes on, waiting only when the queue is full, and never while it holds the backend's lock.
#include "render_queue.hpp"
#include "test_support.hpp"

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"frames come out in the order they went in", [] {
             vcsnx::RenderQueue<int> queue(2u);
             require(queue.try_push(1) && queue.try_push(2), "two fit");
             require(!queue.try_push(3), "a third waits for room");
             int frame = 0;
             require(queue.pop(frame) && frame == 1, "the first");
             require(queue.pop(frame) && frame == 2, "then the second");
         }},
        {"waiting for room returns once the render thread takes a frame", [] {
             vcsnx::RenderQueue<int> queue(1u);
             require(queue.try_push(7), "full");
             std::atomic<bool> waited{false};
             std::thread game([&] {
                 queue.wait_for_room();
                 waited = true;
             });
             std::this_thread::sleep_for(std::chrono::milliseconds(20));
             require(!waited, "still full");
             int frame = 0;
             require(queue.pop(frame) && frame == 7, "taken");
             game.join();
             require(waited, "room");
         }},
        {"every finished frame is counted once for the game thread", [] {
             vcsnx::RenderQueue<int> queue(2u);
             require(!queue.take_produced(), "nothing yet");
             queue.note_produced();
             queue.note_produced();
             require(queue.take_produced(), "frames since the last look");
             require(!queue.take_produced(), "already seen");
         }},
        {"stopping wakes the render thread with nothing to do", [] {
             vcsnx::RenderQueue<int> queue(2u);
             std::atomic<bool> ended{false};
             std::thread render([&] {
                 int frame = 0;
                 while (queue.pop(frame)) {
                 }
                 ended = true;
             });
             queue.stop();
             render.join();
             require(ended, "the loop ended");
             require(!queue.try_push(1), "no frames after stopping");
         }},
        {"nothing queued tells the render thread it may collect the GPU's frame while it waits", [] {
             // Switch session I (2026-10-14): on a vblank without drawing the render thread waited for the GPU's frame
             // before taking the next one, so the next one was never recorded while the GPU drew.
             vcsnx::RenderQueue<int> queue(2u);
             require(queue.nothing_queued(), "empty");
             require(queue.try_push(1), "queued");
             require(!queue.nothing_queued(), "a frame waits");
             int frame = 0;
             require(queue.pop(frame), "taken");
             require(queue.nothing_queued(), "empty again, even while it is worked on");
             queue.stop();
             require(!queue.nothing_queued(), "stopping ends the wait");
         }},
        {"idle is when nothing is queued and the render thread is not working", [] {
             vcsnx::RenderQueue<int> queue(2u);
             require(queue.idle(), "empty");
             require(queue.try_push(1), "queued");
             require(!queue.idle(), "a frame waits");
             int frame = 0;
             require(queue.pop(frame), "taken");
             require(!queue.idle(), "being worked on");
             queue.done();
             require(queue.idle(), "done");
         }},
    });
}
