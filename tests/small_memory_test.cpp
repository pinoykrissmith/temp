// tests/test_small_memory.py: gpu/vk/small_memory_inhale.h and what device_policy.h makes of it.
#include <atomic>
#include <cassert>
#include <cstdio>
#include <thread>
#include <vector>
#include "device_policy.h"
using namespace small_memory;
#undef NDEBUG

int main() {
    // Turnip with 12 GB, and nothing else unless asked
    assert(wanted(true, true, 11576, -1) && wanted(true, true, 7600, -1));
    assert(!wanted(true, true, 15200, -1) && !wanted(false, true, 11576, -1) && !wanted(true, false, 11576, -1));
    assert(!wanted(true, true, 0, -1));
    assert(!wanted(true, true, 11576, 0) && wanted(false, false, 65536, 1));
    // one always works; each more needs its share past what is left alone
    assert(may_work(0, 0) && !may_work(1, kWorkMB + kPerWorkerMB - 1) && may_work(1, kWorkMB + kPerWorkerMB));
    assert(!may_work(3, kWorkMB + 2 * kPerWorkerMB) && may_work(3, kWorkMB + 3 * kPerWorkerMB));

    // eight workers, each holding 700 MB of a pretended 5 GB while it works: never under what is to be left
    {
        Turns turns;
        std::atomic<int64_t> avail{5000}, least{5000};
        std::atomic<int> items{0}, now{0}, most{0};
        std::vector<std::thread> threads;
        for (int t = 0; t < 8; t++)
            threads.emplace_back([&] {
                while (items++ < 64) {
                    turns.enter([&] { return (uint64_t)avail.load(); }, [] { return false; });
                    const int n = ++now;
                    for (int m = most; n > m && !most.compare_exchange_weak(m, n);) {}
                    const int64_t left = avail -= 700;
                    for (int64_t l = least; left < l && !least.compare_exchange_weak(l, left);) {}
                    std::this_thread::sleep_for(std::chrono::milliseconds(3));
                    avail += 700, --now;
                    turns.leave();
                }
            });
        for (auto& t : threads) t.join();
        std::printf("most at work %d, least available %lld MB\n", most.load(), (long long)least.load());
        assert(most > 1 && most < 6 && avail == 5000);
    }
    // no memory at all: one at a time, a stop lets the others go, and one stuck holds them for a while only
    {
        Turns turns;
        const auto none = [] { return (uint64_t)0; };
        turns.enter(none, [] { return false; });
        turns.enter(none, [] { return true; });
        const auto t0 = std::chrono::steady_clock::now();
        turns.enter(none, [] { return false; }, 300);
        assert(std::chrono::steady_clock::now() - t0 >= std::chrono::milliseconds(290));
        assert(!turns.trim_now(kTrimBelowMB) && turns.trim_now(100) && !turns.trim_now(100));
    }
    // the policy
    mkwvk::DeviceFacts f{};
    f.device_type = VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
    f.driver_id = VK_DRIVER_ID_MESA_TURNIP;
    f.vendor_id = 0x5143, f.device_id = 0x6050002, f.device_name = "Turnip Adreno (TM) 650";
    f.allowed_at_start = 7700ull << 20, f.vram_heap = 8682ull << 20, f.ram = 11576ull << 20;
    f.cpus_all = f.cpus_usable = 8;
    auto p = mkwvk::device_policy(f);
    assert(p.texture_budget == kTextureMB << 20 && p.cap_spare_max == kCaptureSpareMB << 20 && p.staging_keep == kStagingKeepMB << 20);
    f.ram = 15200ull << 20;
    p = mkwvk::device_policy(f);
    assert(p.texture_budget > kTextureMB << 20 && p.cap_spare_max == ~0ull);
    f.ram = 11576ull << 20, f.driver_id = VK_DRIVER_ID_MESA_RADV, f.vendor_id = 0x1002;
    p = mkwvk::device_policy(f);
    assert(p.texture_budget > kTextureMB << 20 && p.cap_spare_max == ~0ull && p.staging_keep == 256ull << 20);
    std::puts("ok");
}
