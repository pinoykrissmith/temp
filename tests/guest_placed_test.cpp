// (inhale) gpu/vk/guest_placed_inhale.cpp against a real Vulkan driver, with host/hos_main.c's fault rule (cut out of it by
// tests/test_guest_placed.py): a window of ordinary memory whose pieces become device memory and go back while threads write
// it, GPU copies through the imports' buffers, and the window's contents checked against what was written.
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <signal.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unordered_map>
#include <vector>
#include "vk_loader.h"

namespace mkwvk {
struct Dev {
    VkDevice device = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties memory{};
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t queue_family = 0;
    std::mutex present_mu;
} dev;
void queue_flush_locked() {}
void device_wait_idle_locked();
template <class... A> void logf(const char* f, A... a) { std::printf(f, a...), std::puts(""); }
}   // namespace mkwvk
namespace vkx {
#define DEF(f) PFN_##f f;
VKX_GLOBAL(DEF) VKX_INSTANCE(DEF) VKX_DEVICE(DEF) VKX_DEVICE2(DEF) VKX_DEVICE3(DEF)
}   // namespace vkx
namespace mkwvk { void device_wait_idle_locked() { vkDeviceWaitIdle(dev.device); } }
/* PLACED */

static uint8_t* const kWindow = (uint8_t*)0x200000000000;
constexpr uint64_t kSize = 64ull << 20;
extern "C" {
#include <sched.h>
#define A64_HOST_BASE ((uint64_t)(uintptr_t)kWindow)
#define GUEST_SPACE kSize
#define restrict
/* HOST */
}
static void on_signal(int, siginfo_t* si, void*) {
    if (hos_posix_guest_fault(si->si_addr)) return;
    signal(SIGSEGV, SIG_DFL);
}

// (llvmpipe has no VK_EXT_map_memory_placed yet. Its memory lies in a memfd of its own process, so the extension is played
// over that: the file mapped a second time at the address asked, whole, as Turnip maps its buffer object's)
namespace shim {
PFN_vkAllocateMemory allocate_memory;
PFN_vkFreeMemory free_memory;
PFN_vkMapMemory map_memory;
struct M { VkDeviceSize size; void* at; int fd; off_t in_file; };
std::mutex mu;
std::unordered_map<VkDeviceMemory, M> all;
[[noreturn]] void leave(int status) { std::fflush(stdout), _exit(status); }
/// The file behind the driver's own mapping, and where in it the memory starts
void find_file(VkDevice d, VkDeviceMemory memory, M& m) {
    static std::unordered_map<unsigned long long, int> files;   // (by inode)
    void* p = nullptr;
    if (map_memory(d, memory, 0, VK_WHOLE_SIZE, 0, &p) != VK_SUCCESS) std::puts("FAILED: vkMapMemory"), leave(1);
    const uint64_t at = (uint64_t)(uintptr_t)p;
    unsigned long long lo, hi, off, inode = 0, found = 0;
    char line[512];
    FILE* f = fopen("/proc/self/maps", "r");
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "%llx-%llx %*s %llx %*s %llu", &lo, &hi, &off, &inode) == 4 && at >= lo && at < hi && inode) {
            found = inode, m.in_file = (off_t)(off + at - lo);
            break;
        }
    fclose(f);
    if (!files.count(found))
        for (int fd = 3; found && fd < 4096; fd++) {
            struct stat st;
            if (!fstat(fd, &st) && st.st_ino == found) { files[found] = fd; break; }
        }
    if (!files.count(found) || m.in_file % 4096) std::puts("SKIP: this driver's memory cannot be mapped twice"), leave(77);
    m.fd = files[found];
}
VkResult VKAPI_PTR allocate(VkDevice d, const VkMemoryAllocateInfo* ai, const VkAllocationCallbacks* cb, VkDeviceMemory* out) {
    const VkResult r = allocate_memory(d, ai, cb, out);
    std::lock_guard lk(mu);
    if (r == VK_SUCCESS) find_file(d, *out, all[*out] = {ai->allocationSize});
    return r;
}
VkResult map_it(VkDeviceMemory memory, void* where, void** out) {
    std::lock_guard lk(mu);
    M& m = all.at(memory);
    if (m.at) return VK_ERROR_MEMORY_MAP_FAILED;   // (mapped already: against the rules)
    void* p = mmap(where, m.size, PROT_READ | PROT_WRITE, MAP_SHARED | (where ? MAP_FIXED : 0), m.fd, m.in_file);
    if (p == MAP_FAILED) return VK_ERROR_MEMORY_MAP_FAILED;
    *out = m.at = p;
    return VK_SUCCESS;
}
VkResult VKAPI_PTR map1(VkDevice, VkDeviceMemory m, VkDeviceSize, VkDeviceSize, VkMemoryMapFlags, void** out) { return map_it(m, nullptr, out); }
VkResult VKAPI_PTR map2(VkDevice, const VkMemoryMapInfoKHR* mi, void** out) {
    const auto* at = (const VkMemoryMapPlacedInfoEXT*)mi->pNext;
    return map_it(mi->memory, at ? at->pPlacedAddress : nullptr, out);
}
VkResult VKAPI_PTR unmap2(VkDevice, const VkMemoryUnmapInfoKHR* ui) {
    std::lock_guard lk(mu);
    M& m = all.at(ui->memory);
    if (ui->flags & VK_MEMORY_UNMAP_RESERVE_BIT_EXT) mmap(m.at, m.size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    else munmap(m.at, m.size);
    m.at = nullptr;
    return VK_SUCCESS;
}
void VKAPI_PTR free_it(VkDevice d, VkDeviceMemory memory, const VkAllocationCallbacks* cb) {
    {
        std::lock_guard lk(mu);
        if (all.at(memory).at) std::puts("memory freed while mapped"), shim::leave(1);
        all.erase(memory);
    }
    free_memory(d, memory, cb);
}
}   // namespace shim
#define CHECK(x) do { if (!(x)) std::printf("FAILED line %d: %s\n", __LINE__, #x), shim::leave(1); } while (0)

int main(int argc, char** argv) {
    using namespace mkwvk;
    void* lib = dlopen("libvulkan.so.1", RTLD_NOW);
    if (!lib) return std::puts("SKIP: no Vulkan loader"), 77;
    const auto gipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
#define G(f) vkx::f = (PFN_##f)gipa(nullptr, #f);
    VKX_GLOBAL(G)
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ii.pApplicationInfo = &app;
    VkInstance inst;
    if (vkCreateInstance(&ii, nullptr, &inst) != VK_SUCCESS) return std::puts("SKIP: no Vulkan driver"), 77;
#define I(f) vkx::f = (PFN_##f)gipa(inst, #f);
    VKX_INSTANCE(I)
    uint32_t n = 8;
    VkPhysicalDevice gpus[8];
    vkEnumeratePhysicalDevices(inst, &n, gpus);
    bool found = false;
    for (uint32_t i = 0; i < n && !found; i++) {
        uint32_t c = 0;
        vkEnumerateDeviceExtensionProperties(gpus[i], nullptr, &c, nullptr);
        std::vector<VkExtensionProperties> e(c);
        vkEnumerateDeviceExtensionProperties(gpus[i], nullptr, &c, e.data());
        for (auto& x : e) if (!strcmp(x.extensionName, VK_EXT_MAP_MEMORY_PLACED_EXTENSION_NAME)) found = true;
        dev.physical = gpus[i];
    }
    if (!n) return std::puts("SKIP: no Vulkan device"), 77;
    const bool played = !found || getenv("GUEST_PLACED_PLAYED");
    std::printf("VK_EXT_map_memory_placed: %s\n", played ? "played over the driver's memory file" : "the driver's");
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    vkGetPhysicalDeviceFeatures2(dev.physical, &f2);
    const bool can_sparse = f2.features.sparseBinding;
    VkPhysicalDeviceMapMemoryPlacedFeaturesEXT mp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAP_MEMORY_PLACED_FEATURES_EXT};
    mp.memoryMapPlaced = mp.memoryUnmapReserve = VK_TRUE;
    VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    f12.bufferDeviceAddress = VK_TRUE, f12.pNext = &mp;
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    f13.synchronization2 = VK_TRUE, f13.pNext = &f12;
    VkPhysicalDeviceFeatures2 want{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    want.features.sparseBinding = can_sparse, want.pNext = &f13;
    if (played) f12.pNext = nullptr;
    const float prio = 1;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueCount = 1, qi.pQueuePriorities = &prio;
    const char* real[] = {VK_KHR_MAP_MEMORY_2_EXTENSION_NAME, VK_EXT_MAP_MEMORY_PLACED_EXTENSION_NAME};
    const char* stand_in[] = {VK_KHR_MAP_MEMORY_2_EXTENSION_NAME, VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME};
    const char** exts = played ? stand_in : real;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.pNext = &want, di.queueCreateInfoCount = 1, di.pQueueCreateInfos = &qi, di.enabledExtensionCount = 2, di.ppEnabledExtensionNames = exts;
    CHECK(vkCreateDevice(dev.physical, &di, nullptr, &dev.device) == VK_SUCCESS);
#define D(f) vkx::f = (PFN_##f)vkGetDeviceProcAddr(dev.device, #f);
    VKX_DEVICE(D) VKX_DEVICE2(D) VKX_DEVICE3(D)
    if (played) {
        shim::allocate_memory = vkx::vkAllocateMemory, shim::free_memory = vkx::vkFreeMemory, shim::map_memory = vkx::vkMapMemory;
        vkx::vkAllocateMemory = shim::allocate, vkx::vkFreeMemory = shim::free_it, vkx::vkMapMemory = shim::map1;
        vkx::vkMapMemory2KHR = shim::map2, vkx::vkUnmapMemory2KHR = shim::unmap2;
    }
    vkGetPhysicalDeviceMemoryProperties(dev.physical, &dev.memory);
    vkGetDeviceQueue(dev.device, 0, 0, &dev.queue);

    CHECK(mmap(kWindow, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE | MAP_NORESERVE, -1, 0) == kWindow);
    struct sigaction sa{};
    sa.sa_sigaction = on_signal, sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigaction(SIGSEGV, &sa, nullptr), sigaction(SIGBUS, &sa, nullptr);
    CHECK(placed::init(kWindow, kSize, can_sparse, VK_NULL_HANDLE));
    if (argc > 1 && !strcmp(argv[1], "sparse") && !placed::sparse) std::puts("SKIP: no sparse binding"), shim::leave(77);

    // (the writers: each owns every fourth 64-byte line's counter in the low 32 MB, and counts it up: a lost write shows)
    constexpr uint64_t kBusy = 32ull << 20;
    std::atomic<bool> stop{false};
    std::vector<std::vector<uint32_t>> counts(3, std::vector<uint32_t>(kBusy / 4096));
    std::vector<std::thread> writers;
    for (int t = 0; t < 3; t++)
        writers.emplace_back([&, t] {
            uint32_t x = t * 7919 + 1;
            while (!stop.load(std::memory_order_relaxed))
                for (int k = 0; k < 256; k++) {
                    x = x * 1664525u + 1013904223u;
                    const uint32_t page = (x >> 8) % counts[t].size();
                    volatile uint32_t* const at = (uint32_t*)(kWindow + page * 4096ull + t * 64);
                    if (*at != counts[t][page]) std::printf("thread %d page %u: %u, not %u\n", t, page, *at, counts[t][page]), shim::leave(1);
                    *at = ++counts[t][page];
                }
        });
    // (a system call into the window: tried again while a piece moves)
    std::thread reader([&] {
        int zero = open("/dev/zero", O_RDONLY);
        while (!stop.load(std::memory_order_relaxed)) {
            uint8_t* const at = kWindow + (rand() % (kBusy / 4096)) * 4096ull + 2048;
            ssize_t r;
            while ((r = read(zero, at, 1024)) < 0 && errno == EFAULT && hos_posix_guest_retry(at, 1024)) {}
            if (r != 1024) std::printf("read: %zd (errno %d)\n", r, errno), shim::leave(1);
        }
    });

    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool pool;
    CHECK(vkCreateCommandPool(dev.device, &pi, nullptr, &pool) == VK_SUCCESS);
    VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ca.commandPool = pool, ca.commandBufferCount = 1;
    VkCommandBuffer cmd;
    CHECK(vkAllocateCommandBuffers(dev.device, &ca, &cmd) == VK_SUCCESS);
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence;
    CHECK(vkCreateFence(dev.device, &fi, nullptr, &fence) == VK_SUCCESS);
    const VkBufferUsageFlags usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    uint32_t seed = 12345;
    const auto rnd = [&](uint32_t below) { return seed = seed * 1103515245u + 12345u, (seed >> 8) % below; };
    int rounds = 0;
    std::vector<placed::Import> live;
    const auto drop = [&](size_t i) {
        vkDestroyBuffer(dev.device, live[i].buffer, nullptr);
        for (VkDeviceMemory m : live[i].memory) CHECK(placed::release(m));
        live.erase(live.begin() + i);
    };
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(argc > 2 ? atoi(argv[2]) : 6);
    while (std::chrono::steady_clock::now() < until) {
        // (an import of 1 to 12 MB anywhere, over the pages the writers write too; its last 8 KB the GPU's to copy)
        const uint64_t lo = rnd(48) * (1ull << 20), hi = lo + (1 + rnd(12)) * (1ull << 20);
        if (!placed::sparse) while (!live.empty()) drop(0);
        placed::Import im;
        CHECK(placed::import(lo, hi, usage, im));
        CHECK(placed::covers(lo, lo + 4096) && placed::covers(hi - 4096, hi));
        live.push_back(im);
        uint32_t* const src = (uint32_t*)(kWindow + lo + 3072);   // (between the writers' lines and the reader's bytes)
        volatile uint32_t* const dst = (uint32_t*)(kWindow + hi - 512);
        const uint32_t stamp = rnd(1u << 24);
        for (int i = 0; i < 64; i++) src[i] = stamp + i;
        VkCommandBufferBeginInfo cb{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        vkx::vkBeginCommandBuffer(cmd, &cb);
        const VkBufferCopy copy{3072, hi - lo - 512, 256};
        vkx::vkCmdCopyBuffer(cmd, im.buffer, im.buffer, 1, &copy);
        vkx::vkEndCommandBuffer(cmd);
        VkCommandBufferSubmitInfo ce{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        ce.commandBuffer = cmd;
        VkSubmitInfo2 su{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        su.commandBufferInfoCount = 1, su.pCommandBufferInfos = &ce;
        CHECK(vkx::vkQueueSubmit2(dev.queue, 1, &su, fence) == VK_SUCCESS);
        CHECK(vkx::vkWaitForFences(dev.device, 1, &fence, VK_TRUE, 5000000000ull) == VK_SUCCESS);
        vkx::vkResetFences(dev.device, 1, &fence);
        for (int i = 0; i < 64; i++) CHECK(dst[i] == stamp + i);
        while (live.size() > 4) drop(rnd((uint32_t)live.size()));
        if (rnd(3) == 0) while (placed::give_back()) {}
        for (int i = 0; i < 64; i++) CHECK(dst[i] == stamp + i);   // (kept by the way back)
        rounds++;
    }
    while (!live.empty()) drop(0);
    while (placed::give_back()) {}
    stop = true;
    for (auto& t : writers) t.join();
    reader.join();
    CHECK(placed::pieces.empty() && placed::held.empty() && !placed::covers(0, kSize));
    uint64_t writes = 0;
    for (int t = 0; t < 3; t++)
        for (size_t p = 0; p < counts[t].size(); p++) {
            CHECK(*(uint32_t*)(kWindow + p * 4096 + t * 64) == counts[t][p]);
            writes += counts[t][p];
        }
    std::printf("%s: %d imports, %lld pieces moved in, %lld back, %llu writes by the CPU meanwhile, none lost\n",
                placed::sparse ? "sparse" : "plain", rounds, (long long)placed::moves_in, (long long)placed::moves_out,
                (unsigned long long)writes);
    shim::leave(0);   // (llvmpipe's threads and the exit's destructors do not get on)
}
