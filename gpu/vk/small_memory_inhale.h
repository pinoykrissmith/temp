#pragma once
// (inhale, linux-arm64) Less memory on a handheld with 12 GB or less, whose GPU has no memory of its own (Adreno on Mesa's
// Turnip). The system (Steam, its compositor) holds about 3 GB there, and what the driver allocates cannot be swapped out: on a
// Snapdragon 865 handheld with 11.3 GB the first start stood at 10 GB and the system went down. What upstream limits by memory,
// it limits on RADV and Mesa's Intel driver alone. On these devices:
//  - the shader preparation's workers take their next program only while the memory holds it (Turns), and freed heap goes back
//    to the system while it runs; the driver's compute compiles go through compute_gate.h, as on RADV with 12 GB;
//  - the textures' cache, the capture buffers and the idle staging arenas are kept smaller, and memory is given back earlier.
// Nothing changes on any other GPU, or with 16 GB. Every limit has its own switch already (docs/LINUX-ARM64.md).
// RX_VK_SMALL_MEMORY=1: on whatever the device; 0: off. tests/test_small_memory.py.
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace small_memory {

constexpr uint64_t kRamMB = 13312;          // (a 12 GB device is under it, a 16 GB one is not: compute_gate.h kRadvSmallRamMB)
constexpr uint64_t kTextureMB = 1536;       // (the textures' cache at most: what an 8 GB device gets)
constexpr uint64_t kCaptureArenaMB = 256;   // (the capture arena: one block, where 768 is the default)
constexpr uint64_t kCaptureSpareMB = 32;    // (and the spare capture buffers beside it)
constexpr uint64_t kStagingKeepMB = 128;
constexpr uint64_t kAvailReserveMB = 2048;  // (below this much available, play gives memory back: linux_pressure.h)
constexpr uint64_t kWorkMB = 2048;          // (left available by the preparation)
constexpr uint64_t kPerWorkerMB = 512;      // (and for each worker already at work: prepare_workers.h measured 400-520 MB)
constexpr uint64_t kTrimBelowMB = 4096;     // (freed heap goes back to the system below this much available)
constexpr int kLongestWaitMs = 10000;       // (a worker stuck in the driver must not hold the others for good)

inline bool wanted(bool turnip, bool integrated, uint64_t ram_mb, int asked) {   // (asked: RX_VK_SMALL_MEMORY, -1 when it is not set)
    if (asked >= 0) return asked != 0;
    return turnip && integrated && ram_mb && ram_mb < kRamMB;
}

/// Whether one more worker starts its next program beside `working` others. One always may
inline bool may_work(unsigned working, uint64_t avail_mb) { return !working || avail_mb >= kWorkMB + working * kPerWorkerMB; }

/// The preparation's workers at work now
class Turns {
public:
    template <class Avail, class Stop>
    void enter(Avail&& avail, Stop&& stop, int longest_ms = kLongestWaitMs) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(longest_ms);
        std::unique_lock lk(mu);
        while (!may_work(working_, avail()) && !stop() && std::chrono::steady_clock::now() < until)
            cv.wait_for(lk, std::chrono::milliseconds(100));
        working_++;
    }
    void leave() {
        {
            std::lock_guard lk(mu);
            working_--;
        }
        cv.notify_one();
    }
    /// True for one caller every `every_ms`, while little is available
    bool trim_now(uint64_t avail_mb, int every_ms = 5000) {
        if (avail_mb >= kTrimBelowMB) return false;
        std::lock_guard lk(mu);
        const auto now = std::chrono::steady_clock::now();
        if (trimmed_ && now - trimmed_at_ < std::chrono::milliseconds(every_ms)) return false;
        trimmed_ = true, trimmed_at_ = now;
        return true;
    }

private:
    std::mutex mu;
    std::condition_variable cv;
    unsigned working_ = 0;
    bool trimmed_ = false;
    std::chrono::steady_clock::time_point trimmed_at_;
};

}  // namespace small_memory
