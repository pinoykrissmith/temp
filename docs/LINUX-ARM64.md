# Inhale on Linux ARM64

What this port changes, for Adreno GPUs with Mesa's Turnip first (tested against its limits on an Adreno 650) and for any
other Vulkan 1.3 GPU.

## Getting the AppImage

`.github/workflows/linux-arm64.yml` makes `Inhale-aarch64.AppImage` on GitHub's ARM64 runner and uploads it to gofile.io. The
link is in the run's summary. It is the only workflow, and it builds for Linux ARM64 only. **No game file goes in the
repository**: the AppImage carries the sources and every tool, and builds the game on the device.

## Playing

1. Put the AppImage in a folder of its own that you can write to, make it executable and start it.
2. The setup window asks for your copy of the game (`.nup`). It is read where it is, so it may be on an SD card.
3. The first start builds the game: about 15 GB free are needed. It takes long on a handheld (hours are possible), so keep it on its charger.
   Later starts go straight to the game. A new AppImage beside the same `data` folder builds again.

The device needs glibc 2.39 (Ubuntu 24.04, or any current Arch or Fedora) and Vulkan 1.3.

If memory runs out while building, `INHALE_MEM_LIMIT_GB=6` in front of the command keeps the compilers within 6 GB.

## The data folder

Everything is in `data`, beside the AppImage (`packaging/linux/AppRun`, `INHALE_DATA_DIR`):

| Folder | Was | Holds |
|---|---|---|
| `data/` | `~/.local/share/inhale` | screenshots, recordings, `nfc/`, and the program and the built game in `Inhale/` |
| `data/profile/` | `~/.config/Inhale` | settings, saves, mods |
| `data/cache/` | `~/.cache/inhale` | the build's work files and the shader caches |

The first start without a `data` folder copies the older folders into it and leaves them as they were.

## Guest memory on Turnip

The game and the GPU must use the same bytes. On a PC the renderer imports the game's memory with
`VK_EXT_external_memory_host`, which Turnip does not have. `gpu/vk/guest_placed_inhale.cpp` does what Recompia does on Adreno, the
other way round: the game's memory becomes the driver's. Each 4 MB piece of a pool the GPU uses is copied once into host
visible, coherent, cached device memory, and that memory is mapped at the same address.

What the earlier TMSRecomp port to the same GPU showed decides the details:

- **A mapping of GPU memory is never split.** Up to Linux 7.2 the msm driver finds a faulting page by its distance from the start
  of its mapping, so `mprotect` on a part gives wrong pages. Recompia finds the game's writes with `mprotect`; here Inhale's own
  soft marks (each store marks its page) do that, and nothing changes the protection of a piece.
- **The driver maps the memory at the game's address itself** (`VK_EXT_map_memory_placed`), instead of the mapping being moved
  behind its back.
- **No udmabuf**: the msm driver maps such an import uncached.

The pieces are bound to one sparse buffer per pool, which Turnip has from Linux 6.17 on (VM_BIND). On an older kernel each pool
is one piece: it works the same, but a pool that grows waits for the GPU once.

The log says which way was chosen, after testing it: `vk: guest memory in the GPU's own, mapped at the game's addresses`.
`RX_VK_PLACED_SPARSE=0` turns the sparse buffers off.

## Memory on a 12 GB handheld

The system takes about 3 GB of it, and what the GPU driver allocates cannot be swapped out. So with Turnip and under 13 GB of RAM
(`gpu/vk/small_memory_inhale.h`):

- **Building the game:** the compilers leave 3 GB free instead of 1.5 (this goes by the RAM alone; `INHALE_MEM_RESERVE_GB`), and
  the shader preparation no longer runs beside a compiler when there is no room for both.
- **Preparing the shaders:** a worker starts its next shader only with 2 GB available, and 512 MB more for each one already at work.
  The large compute shaders go through the gate Radeon handhelds with 12 GB have (`gpu/vk/compute_gate.h`). Memory the compiler
  freed goes back to the system every few seconds. This takes longer when memory is short.
- **Playing:** textures keep at most 1.5 GB (was 2), the capture buffers start at 256 MB (was 768), idle staging memory at 128 MB (was 256),
  and memory is given back from 2 GB available on (was 1.5).

`RX_VK_SMALL_MEMORY=0` turns the last two off, and `1` turns them on for any GPU. If textures turn blurry or reload in play,
try that first. Single limits: `RX_VK_CAP_ARENA_MB`, `RX_VK_AVAIL_RESERVE_MB`, `RX_VK_COMPUTE_AT_ONCE`.

## Other changes for ARM64 and Adreno

- The game is compiled for the device's own CPU, the prebuilt parts for Cortex-A76 and newer.
- The cloth code, written with x86 vector instructions, runs on NEON through sse2neon with the same results bit for bit
  (`game/crates/cloth/kernels/arm64`).
- Adreno 6xx has no 8-bit storage buffers and no 64-bit floats: the shader translator uses 32-bit forms (`gpu/vk/shader_caps_inhale.h`),
  and the texture unpacking shader has none either.
- Small buffers start where the driver allows it (one texel), not only at multiples of 64 bytes.
- NVIDIA DLSS is not offered: NVIDIA has none for Linux ARM64.
- The build tools for ARM64 are made by `builder/tools/linux-arm64/*.sh` in the workflow, and `packaging/linux/lock_arm64.py` writes
  their lines in `tools.lock`.
