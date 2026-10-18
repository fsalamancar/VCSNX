// Texture entries replaced or evicted while frames are still being finished (platform/switch/delayed_release.hpp):
// they are destroyed only once no handed-over frame and no GPU work can still use them.
#include "delayed_release.hpp"
#include "test_support.hpp"

#include <string>
#include <vector>

int main() {
    using vcsnx_test::require;
    return vcsnx_test::run({
        {"an entry is released only after the given number of finishes", [] {
             // Switch 2026-10-14 (render thread): an HD swap's old entry was destroyed on the next finish while the
             // frame the GE worker was filling still drew with it: nvk_bind_descriptor_sets on a freed set.
             vcsnx::DelayedRelease<int> pending(4u);
             pending.retire(7);
             std::vector<int> released;
             for (int finish = 1; finish <= 3; ++finish) {
                 pending.tick([&](int &entry) { released.push_back(entry); });
                 require(released.empty(), "not yet after finish " + std::to_string(finish));
             }
             pending.tick([&](int &entry) { released.push_back(entry); });
             require(released == std::vector<int>{7}, "after the fourth");
             require(pending.size() == 0u, "gone");
         }},
        {"each entry keeps its own age", [] {
             vcsnx::DelayedRelease<int> pending(2u);
             std::vector<int> released;
             const auto release = [&](int &entry) { released.push_back(entry); };
             pending.retire(1);
             pending.tick(release);
             pending.retire(2);
             pending.tick(release);
             require(released == std::vector<int>{1}, "the older one first");
             pending.tick(release);
             require(released == (std::vector<int>{1, 2}), "then the newer one");
         }},
        {"everything can be released at once when the backend goes", [] {
             vcsnx::DelayedRelease<int> pending(8u);
             pending.retire(1);
             pending.retire(2);
             std::vector<int> released;
             pending.release_all([&](int &entry) { released.push_back(entry); });
             require(released == (std::vector<int>{1, 2}) && pending.size() == 0u, "both");
         }},
    });
}
