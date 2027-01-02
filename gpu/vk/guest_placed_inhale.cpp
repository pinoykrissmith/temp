// (inhale, linux-arm64) guest_placed_inhale.h's code.
#ifdef __linux__
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <sys/mman.h>
#include <unistd.h>
#include "vk_internal.h"
#include "guest_placed_inhale.h"
#include "vk_work.h"   // (after the others: the calls below reach the recorder's boundaries)

namespace mkwvk {
namespace placed {

// (host/hos_main.c: a write to a page being moved waits in the fault handler, and a system call refused one is tried again)
typedef void (*MoveFn)(uint64_t lo, uint64_t hi);
static MoveFn moving() {
    static const MoveFn fn = (MoveFn)dlsym(RTLD_DEFAULT, "hos_posix_guest_moving");
    return fn;
}

static double ms_since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}

static bool map_at(VkDeviceMemory memory, uint64_t size, void* at) {
    VkMemoryMapPlacedInfoEXT where{VK_STRUCTURE_TYPE_MEMORY_MAP_PLACED_INFO_EXT};
    where.pPlacedAddress = at;
    VkMemoryMapInfoKHR mi{VK_STRUCTURE_TYPE_MEMORY_MAP_INFO_KHR};
    mi.memory = memory;
    mi.size = size;
    if (at) mi.pNext = &where, mi.flags = VK_MEMORY_MAP_PLACED_BIT_EXT;
    void* got = nullptr;
    return vkMapMemory2KHR(dev.device, &mi, &got) == VK_SUCCESS && (!at || got == at);
}
/// Its address stays reserved, without access, until something else is mapped there
static bool unmap_reserved(VkDeviceMemory memory) {
    VkMemoryUnmapInfoKHR ui{VK_STRUCTURE_TYPE_MEMORY_UNMAP_INFO_KHR};
    ui.flags = VK_MEMORY_UNMAP_RESERVE_BIT_EXT;
    ui.memory = memory;
    return vkUnmapMemory2KHR(dev.device, &ui) == VK_SUCCESS;
}

static VkDeviceMemory allocate(uint64_t size, VkResult* why = nullptr) {
    VkMemoryAllocateFlagsInfo fl{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
    fl.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.pNext = &fl;
    ai.allocationSize = size;
    ai.memoryTypeIndex = type;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    const VkResult r = vkAllocateMemory(dev.device, &ai, nullptr, &memory);
    if (why) *why = r;
    return r == VK_SUCCESS ? memory : VK_NULL_HANDLE;
}

/// Pages copied. Those that are all zero are left out where the target is fresh (its pages read as zero, and stay unbacked);
/// device memory may hold anything (a driver may hand out what was freed before), so they are cleared there
static void copy_pages(uint8_t* to, const uint8_t* from, uint64_t size, bool fresh) {
    for (uint64_t at = 0; at < size; at += 4096) {
        const uint64_t* w = (const uint64_t*)(from + at);
        uint64_t any = 0;
        for (int i = 0; i < 512 && !any; i += 8) any = w[i] | w[i + 1] | w[i + 2] | w[i + 3] | w[i + 4] | w[i + 5] | w[i + 6] | w[i + 7];
        if (any) std::memcpy(to + at, from + at, 4096);
        else if (!fresh) std::memset(to + at, 0, 4096);
    }
}

/// Guest [lo, hi) becomes device memory, its contents kept (mu held; no piece in it)
static bool move_in(uint64_t lo, uint64_t hi, VkResult& why) {
    const uint64_t size = hi - lo;
    uint8_t* const at = window + lo;
    const VkDeviceMemory memory = allocate(size, &why);
    if (!memory) return false;
    void* staging = nullptr;
    if ((why = vkMapMemory(dev.device, memory, 0, VK_WHOLE_SIZE, 0, &staging)) != VK_SUCCESS || !staging) {
        vkFreeMemory(dev.device, memory, nullptr);
        return false;
    }
    if (moving()) moving()(lo, hi);
    bool ok = mprotect(at, size, PROT_READ) == 0;
    if (ok) {
        copy_pages((uint8_t*)staging, at, size, false);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        VkMemoryUnmapInfoKHR ui{VK_STRUCTURE_TYPE_MEMORY_UNMAP_INFO_KHR};
        ui.memory = memory;
        ok = vkUnmapMemory2KHR(dev.device, &ui) == VK_SUCCESS && map_at(memory, size, at);
        if (!ok) mprotect(at, size, PROT_READ | PROT_WRITE);   // (a refused mapping left the pages as they were)
    }
    if (moving()) moving()(0, 0);
    if (!ok) {
        why = VK_ERROR_MEMORY_MAP_FAILED;
        vkFreeMemory(dev.device, memory, nullptr);
        return false;
    }
    pieces[lo] = {hi, memory};
    held[memory] = {0, lo, true};
    bytes_now += size, bytes_peak = std::max(bytes_peak, bytes_now), moves_in++;
    return true;
}

/// A piece becomes ordinary memory again, its contents kept (mu held). Its device memory stays while an import holds it
static bool move_out(uint64_t lo) {
    const auto it = pieces.find(lo);
    if (it == pieces.end()) return true;
    const Piece p = it->second;
    const uint64_t size = p.hi - lo;
    uint8_t* const at = window + lo;
    void* fresh = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (fresh == MAP_FAILED) return false;
    madvise(fresh, size, MADV_NOHUGEPAGE);   // (as the window: hos_main.c reserve_guest)
    if (moving()) moving()(lo, p.hi);
    bool ok = mprotect(at, size, PROT_READ) == 0;   // (the whole mapping: it is not split)
    if (ok) {
        copy_pages((uint8_t*)fresh, at, size, true);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        ok = unmap_reserved(p.memory);
        if (ok && mremap(fresh, size, size, MREMAP_MAYMOVE | MREMAP_FIXED, at) != at) {
            logf("vk: guest %#llx..%#llx could not be put back (errno %d): the game cannot go on", (unsigned long long)lo,
                 (unsigned long long)p.hi, errno);
            abort();
        }
        if (!ok) mprotect(at, size, PROT_READ | PROT_WRITE);
    }
    if (moving()) moving()(0, 0);
    if (!ok) {
        munmap(fresh, size);
        return false;
    }
    pieces.erase(it);
    bytes_now -= size, moves_out++;
    Held& h = held[p.memory];
    h.mapped = false;
    if (!h.uses) {
        held.erase(p.memory);
        vkFreeMemory(dev.device, p.memory, nullptr);
    }
    return true;
}

/// Whether a page of [lo, hi) is device memory: never to be discarded or protected on its own
bool covers(uint64_t lo, uint64_t hi) {
    if (!enabled) return false;
    std::lock_guard lk(mu);
    auto it = pieces.lower_bound(hi);
    if (it == pieces.begin()) return false;
    --it;
    return it->second.hi > lo;
}

/// An import's memory let go: true when it is one of the pieces (vkFreeMemory is not for the caller then)
bool release(VkDeviceMemory memory) {
    if (!enabled || !memory) return false;
    std::lock_guard lk(mu);
    const auto it = held.find(memory);
    if (it == held.end()) return false;
    if (it->second.uses) it->second.uses--;
    if (!it->second.uses) {
        if (it->second.mapped) unused.push_back(memory);
        else held.erase(it), vkFreeMemory(dev.device, memory, nullptr);
    }
    return true;
}
/// One piece no import holds put back (the import thread, between imports); false when none is left
bool give_back() {
    if (!enabled) return false;
    std::lock_guard lk(mu);
    while (!unused.empty()) {
        const VkDeviceMemory memory = unused.back();
        unused.pop_back();
        const auto it = held.find(memory);
        if (it == held.end() || it->second.uses || !it->second.mapped) continue;
        move_out(it->second.lo);
        return true;
    }
    return false;
}

static VkResult bind_and_wait(const VkBindSparseInfo& bind) {
    static VkFence fence = VK_NULL_HANDLE;   // (mu held)
    if (!fence) {
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (const VkResult r = vkCreateFence(dev.device, &fi, nullptr, &fence); r != VK_SUCCESS) return r;
    }
    VkResult r;
    if (bind_queue) {
        r = (vkx::vkQueueBindSparse)(bind_queue, 1, &bind, fence);   // (its own queue: not behind the frames being drawn)
    } else {
        std::lock_guard qk(dev.present_mu);
        queue_flush_locked();
        r = vkQueueBindSparse(dev.queue, 1, &bind, fence);
    }
    if (r != VK_SUCCESS) return r;
    r = (vkx::vkWaitForFences)(dev.device, 1, &fence, VK_TRUE, UINT64_MAX);
    (vkx::vkResetFences)(dev.device, 1, &fence);
    return r;
}

/// A buffer over guest [lo, hi) (page aligned), the pages device memory from here on. usage: the buffer's
bool import(uint64_t lo, uint64_t hi, VkBufferUsageFlags usage, Import& out) {
    std::lock_guard lk(mu);
    const auto t0 = std::chrono::steady_clock::now();
    out = {};
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = hi - lo;
    bi.usage = usage;
    if (sparse) bi.flags = VK_BUFFER_CREATE_SPARSE_BINDING_BIT;
    if ((out.result = vkCreateBuffer(dev.device, &bi, nullptr, &out.buffer)) != VK_SUCCESS) {
        out.buffer = VK_NULL_HANDLE;
        return false;
    }
    const auto fail = [&](VkResult r) {
        out.result = r;
        vkDestroyBuffer(dev.device, out.buffer, nullptr);
        out.buffer = VK_NULL_HANDLE;
        // (pieces made for it stay device memory, used by nothing: put back with the others)
        for (VkDeviceMemory m : out.memory)
            if (Held& h = held[m]; --h.uses == 0) unused.push_back(m);
        out.memory.clear();
        return false;
    };
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(dev.device, out.buffer, &req);
    if (!(req.memoryTypeBits >> type & 1)) return fail(VK_ERROR_FORMAT_NOT_SUPPORTED);
    VkResult why = VK_SUCCESS;
    if (sparse) {
        // (the block a bind may start at: the import's own alignment is a page, which Turnip's is too. A device with larger
        // blocks is served as long as the import starts at one)
        const uint64_t block = std::max<uint64_t>(req.alignment, 4096);
        const uint64_t end = lo + req.size;   // (the size rounded up to a block: the window's next pages, never reached)
        if (lo % block || end > window_size || (kPiece % block)) return fail(VK_ERROR_FEATURE_NOT_PRESENT);
        std::vector<VkSparseMemoryBind> binds;
        for (uint64_t at = lo; at < end;) {
            const uint64_t plo = at / kPiece * kPiece, phi = std::min(plo + kPiece, window_size);
            auto it = pieces.find(plo);
            if (it == pieces.end()) {
                if (!move_in(plo, phi, why)) return fail(why);
                it = pieces.find(plo);
            }
            const uint64_t n = std::min(end, phi) - at;
            binds.push_back({at - lo, n, it->second.memory, at - plo, 0});
            held[it->second.memory].uses++;
            out.memory.push_back(it->second.memory);
            at += n;
        }
        VkSparseBufferMemoryBindInfo bb{out.buffer, (uint32_t)binds.size(), binds.data()};
        VkBindSparseInfo si{VK_STRUCTURE_TYPE_BIND_SPARSE_INFO};
        si.bufferBindCount = 1;
        si.pBufferBinds = &bb;
        if ((why = bind_and_wait(si)) != VK_SUCCESS) return fail(why);
    } else {
        // (one piece of its own size. Older pieces in its way are put back first, once the GPU is done with them: what it
        // still writes through their buffers after that is lost, so nothing may be running)
        std::vector<uint64_t> older;
        for (auto it = pieces.lower_bound(hi); it != pieces.begin();) {
            --it;
            if (it->second.hi > lo) older.push_back(it->first);
            else break;   // (disjoint: none further down reaches lo)
        }
        if (!older.empty()) {
            std::lock_guard qk(dev.present_mu);
            device_wait_idle_locked();   // (held submits out first)
        }
        for (uint64_t o : older)
            if (!move_out(o)) return fail(VK_ERROR_MEMORY_MAP_FAILED);
        if (req.size > hi - lo) return fail(VK_ERROR_OUT_OF_DEVICE_MEMORY);
        if (!move_in(lo, hi, why)) return fail(why);
        const VkDeviceMemory memory = pieces[lo].memory;
        held[memory].uses++;
        out.memory.push_back(memory);
        if ((why = vkBindBufferMemory(dev.device, out.buffer, memory, 0)) != VK_SUCCESS) return fail(why);
    }
    move_ms += ms_since(t0);
    static int64_t imports = 0;
    if (++imports <= 4 || imports % 64 == 0)
        logf("vk: guest memory shared with the GPU: %llu MB in %zu pieces (at most %llu MB), %lld moved in, %lld put back, %lld "
             "imports, %.0f ms in all", (unsigned long long)(bytes_now >> 20), pieces.size(), (unsigned long long)(bytes_peak >> 20),
             (long long)moves_in, (long long)moves_out, (long long)imports, move_ms);
    return true;
}

/// The whole way tried on scratch memory before the game's depends on it: bytes written through the CPU's cache before and after
/// the move are what the GPU copies, and what the GPU writes is what the CPU reads, across two pieces when they are bound to one
/// sparse buffer. "" when it works, else what went wrong
static const char* self_test() {
    constexpr uint64_t kHalf = 64 << 10, kAll = 2 * kHalf;
    uint8_t* at = (uint8_t*)mmap(nullptr, kAll, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (at == MAP_FAILED) return "no memory";
    const char* wrong = "";
    const int n = sparse ? 2 : 1;
    const uint64_t part = kAll / n;
    VkDeviceMemory memory[2]{};
    VkBuffer buffer = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkFence done = VK_NULL_HANDLE;
    uint32_t* const words = (uint32_t*)at;
    constexpr uint32_t kWords = kAll / 4, kHalfWords = kHalf / 4;
    for (uint32_t i = 0; i < kWords; i++) words[i] = i * 0x9E3779B1u;
    do {
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size = kAll;
        bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                   VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        if (sparse) bi.flags = VK_BUFFER_CREATE_SPARSE_BINDING_BIT;
        if (vkCreateBuffer(dev.device, &bi, nullptr, &buffer) != VK_SUCCESS) { buffer = VK_NULL_HANDLE, wrong = "no buffer"; break; }
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(dev.device, buffer, &req);
        if (!(req.memoryTypeBits >> type & 1) || req.size > kAll || part % std::max<uint64_t>(req.alignment, 1)) {
            wrong = "the buffer does not take that memory";
            break;
        }
        for (int i = 0; i < n && !*wrong; i++) {
            void* staging = nullptr;
            memory[i] = allocate(part);
            if (!memory[i] || vkMapMemory(dev.device, memory[i], 0, VK_WHOLE_SIZE, 0, &staging) != VK_SUCCESS) { wrong = "no memory"; break; }
            std::memcpy(staging, at + i * part, part);
            if (!unmap_reserved(memory[i]) || !map_at(memory[i], part, at + i * part)) wrong = "the memory is not mapped where it is asked";
        }
        if (*wrong) break;
        if (sparse) {
            const VkSparseMemoryBind b[2] = {{0, part, memory[0], 0, 0}, {part, part, memory[1], 0, 0}};
            VkSparseBufferMemoryBindInfo bb{buffer, 2, b};
            VkBindSparseInfo si{VK_STRUCTURE_TYPE_BIND_SPARSE_INFO};
            si.bufferBindCount = 1, si.pBufferBinds = &bb;
            if (bind_and_wait(si) != VK_SUCCESS) { wrong = "the sparse bind failed"; break; }
        } else if (vkBindBufferMemory(dev.device, buffer, memory[0], 0) != VK_SUCCESS) {
            wrong = "the bind failed";
            break;
        }
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.queueFamilyIndex = dev.queue_family;
        VkCommandBufferAllocateInfo ci{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        if (vkCreateCommandPool(dev.device, &pi, nullptr, &pool) != VK_SUCCESS) { pool = VK_NULL_HANDLE, wrong = "no commands"; break; }
        ci.commandPool = pool, ci.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, ci.commandBufferCount = 1;
        if (vkAllocateCommandBuffers(dev.device, &ci, &cmd) != VK_SUCCESS || vkCreateFence(dev.device, &fi, nullptr, &done) != VK_SUCCESS) {
            wrong = "no commands";
            break;
        }
        // (the CPU's turn again, through the new mapping; then the first half copied over the second by the GPU, twice, the CPU
        // writing in between: cache lines it holds must not hide what the GPU wrote, nor the GPU's caches what it wrote)
        for (uint32_t round = 0; round < 2 && !*wrong; round++) {
            for (uint32_t i = 0; i < kHalfWords; i++) words[i] = (i + round) * 0x85EBCA6Bu;
            uint32_t seen = 0;
            for (uint32_t i = 0; i < kHalfWords; i++) seen ^= ((volatile uint32_t*)words)[kHalfWords + i];   // (into the cache)
            (void)seen;
            VkCommandBufferBeginInfo cb{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            cb.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            (vkx::vkBeginCommandBuffer)(cmd, &cb);
            const VkBufferCopy copy{0, kHalf, kHalf};
            (vkx::vkCmdCopyBuffer)(cmd, buffer, buffer, 1, &copy);
            VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
            mb.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT, mb.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            mb.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT, mb.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
            VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            di.memoryBarrierCount = 1, di.pMemoryBarriers = &mb;
            (vkx::vkCmdPipelineBarrier2)(cmd, &di);
            (vkx::vkEndCommandBuffer)(cmd);
            VkCommandBufferSubmitInfo ce{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
            ce.commandBuffer = cmd;
            VkSubmitInfo2 su{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
            su.commandBufferInfoCount = 1, su.pCommandBufferInfos = &ce;
            VkResult r;
            {
                std::lock_guard qk(dev.present_mu);
                r = (vkx::vkQueueSubmit2)(dev.queue, 1, &su, done);
            }
            if (r != VK_SUCCESS || (vkx::vkWaitForFences)(dev.device, 1, &done, VK_TRUE, 5000000000ull) != VK_SUCCESS) {
                wrong = "the GPU did not run the test";
                return wrong;   // (nothing can be freed under it: the renderer does not start)
            }
            (vkx::vkResetFences)(dev.device, 1, &done);
            (vkx::vkResetCommandPool)(dev.device, pool, 0);
            for (uint32_t i = 0; i < kHalfWords && !*wrong; i++)
                if (((volatile uint32_t*)words)[kHalfWords + i] != (i + round) * 0x85EBCA6Bu)
                    wrong = "the CPU and the GPU do not see each other's writes";
        }
    } while (false);
    if (done) vkDestroyFence(dev.device, done, nullptr);
    if (pool) (vkx::vkDestroyCommandPool)(dev.device, pool, nullptr);
    if (buffer) vkDestroyBuffer(dev.device, buffer, nullptr);
    for (int i = 0; i < n; i++)
        if (memory[i]) unmap_reserved(memory[i]), vkFreeMemory(dev.device, memory[i], nullptr);
    munmap(at, kAll);
    return wrong;
}

/// The device's side is there (guest_placed_wanted, vk_main.cpp) and works; the window: the guest's. False: said why
bool init(uint8_t* base, uint64_t size, bool can_sparse, VkQueue binds) {
    window = base, window_size = size, bind_queue = binds;
    if (!vkMapMemory2KHR || !vkUnmapMemory2KHR) return false;
    if (sysconf(_SC_PAGE_SIZE) != 4096) {
        logf("vk: guest memory in the GPU's: this kernel's pages are %ld bytes, 4096 are needed", sysconf(_SC_PAGE_SIZE));
        return false;
    }
    for (uint32_t i = 0; i < dev.memory.memoryTypeCount && type == UINT32_MAX; i++)
        if ((dev.memory.memoryTypes[i].propertyFlags & kShared) == kShared) type = i;
    if (type == UINT32_MAX) {
        logf("vk: guest memory in the GPU's: no memory type is host visible, coherent and cached");
        return false;
    }
    const char* const e = getenv("RX_VK_PLACED_SPARSE");
    for (sparse = can_sparse && !(e && !atoi(e));; sparse = false) {
        const char* const wrong = self_test();
        if (!*wrong) break;
        logf("vk: guest memory in the GPU's, %s: the test failed: %s", sparse ? "sparse buffers" : "one buffer a piece", wrong);
        if (!sparse || !strcmp(wrong, "the GPU did not run the test")) return false;
    }
    enabled = true;
    logf("vk: guest memory in the GPU's own, mapped at the game's addresses (VK_EXT_map_memory_placed, type %u): tested, %s", type,
         !sparse     ? "one buffer a piece (no sparse binding: Linux 6.17 and Mesa 25.3 or newer have it on Adreno)"
         : bind_queue ? "sparse buffers over 4 MB pieces, bound on their own queue"
                      : "sparse buffers over 4 MB pieces");
    return true;
}

} // namespace placed
} // namespace mkwvk
#endif
