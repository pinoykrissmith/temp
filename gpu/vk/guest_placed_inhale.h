#pragma once
// (inhale, linux-arm64) Guest memory the GPU uses in place on a driver without VK_EXT_external_memory_host: Mesa's Turnip
// (Qualcomm Adreno). It cannot import the game's pages, so it goes the other way round, as Recompia does on Adreno
// (os_android_ahb.cpp, pool_ahb): the pages become the driver's. A piece of the guest window is copied once into device memory
// that is host visible, coherent and cached, and that memory is then mapped at the piece's own guest address. The game and the
// GPU use the same bytes from then on, nothing is copied after that, and no address changes.
//
// What TMSRecomp's port to the same GPU found out decides how it is done:
//  - A mapping of a buffer object is never split. Up to Linux 7.2 the kernel's msm driver finds a faulting page by its distance
//    from the start of its mapping, so mprotect, munmap or madvise on part of one gives the rest of it wrong pages. A piece is
//    mapped whole and unmapped whole, and nothing else changes its protection. That rules out Recompia's write watch, which is
//    mprotect; Inhale's is the soft one (rt/a64.h A64_MARK: a store marks its page), which needs no protection at all.
//  - The driver unmaps the address it knows when the memory is freed. TMSRecomp moved the mapping with mremap behind the
//    driver's back and had to guard the old address. VK_EXT_map_memory_placed maps it at the guest address in the first place.
//  - A dma-buf of guest memory is mapped uncached by the msm driver's importer, and is not coherent with the game's cached
//    pages: the udmabuf way (import_dma_buf) is not used.
//
// Pieces: kPiece bytes, aligned, each its own VkDeviceMemory, held in a table. An import is a sparse buffer over its pieces
// (Turnip: VM_BIND, Linux 6.17 or newer), so a pool made again larger over imported ones binds the same pieces again: nothing is
// moved, and the old buffer stays valid for the submissions still using it. A piece no import holds goes back to ordinary
// memory on the import thread: its pages that are all zero cost no memory then (Recompia's zero_reclaim, done at that point).
//
// Without sparse buffers an import is one piece of the import's own size. One made over older pieces waits for the GPU, puts
// those back and makes its own.
//
// RX_VK_GUEST_PLACED=1: this way though the driver can import host memory (for tests); 0: never. RX_VK_PLACED_SPARSE=0: no sparse
// buffers.
#ifdef __linux__
#define INHALE_GUEST_PLACED 1
#include <cstdint>
#include <map>
#include <mutex>
#include <unordered_map>
#include <vector>
#include "vk_loader.h"

namespace mkwvk {
namespace placed {

constexpr uint64_t kPiece = 4ull << 20;
constexpr VkMemoryPropertyFlags kShared =
    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;

struct Piece {
    uint64_t hi = 0;
    VkDeviceMemory memory = VK_NULL_HANDLE;
};
struct Held {          // (a piece's memory: the imports over it, and where it is mapped)
    uint32_t uses = 0;
    uint64_t lo = 0;
    bool mapped = false;   // (in the guest window; false: put back, kept for the GPU's sake until the last import goes)
};
inline std::mutex mu;                                     // (the table and the moves: one at a time)
inline std::map<uint64_t, Piece> pieces;                  // (by lo; disjoint)
inline std::unordered_map<VkDeviceMemory, Held> held;
inline std::vector<VkDeviceMemory> unused;                // (with no import: put back by give_back)
inline bool enabled = false, sparse = false;
inline uint32_t type = UINT32_MAX;
inline uint8_t* window = nullptr;
inline uint64_t window_size = 0;
inline uint64_t bytes_now = 0, bytes_peak = 0;
inline int64_t moves_in = 0, moves_out = 0;
inline double move_ms = 0;
inline VkQueue bind_queue = VK_NULL_HANDLE;               // (a queue of a family that only binds; null: dev.queue)

struct Import {
    VkBuffer buffer = VK_NULL_HANDLE;
    std::vector<VkDeviceMemory> memory;
    VkResult result = VK_SUCCESS;
};

/// The device's side is there (guest_placed_wanted, vk_main.cpp) and works; the window: the guest's. False: said why
bool init(uint8_t* base, uint64_t size, bool can_sparse, VkQueue binds);
/// A buffer over guest [lo, hi) (page aligned), the pages device memory from here on. usage: the buffer's
bool import(uint64_t lo, uint64_t hi, VkBufferUsageFlags usage, Import& out);
/// An import's memory let go: true when it is one of the pieces (vkFreeMemory is not for the caller then)
bool release(VkDeviceMemory memory);
/// One piece no import holds put back (the import thread, between imports); false when none is left
bool give_back();
/// Whether a page of [lo, hi) is device memory: never to be discarded or protected on its own
bool covers(uint64_t lo, uint64_t hi);

} // namespace placed
} // namespace mkwvk
#endif
