# Linux: current support and manual builds

Kalamar's engine includes an x86-64 Linux backend using SDL3 and Vulkan, and the launcher with its install wizard runs
on x86-64 Linux too, as an experimental AppImage: a release carries `Kalamar_<version>_amd64.AppImage` beside the
Windows programs. [The Linux launcher guide](../LINUX.md) says how to run it, what the wizard needs from your system
(it uses the system's compiler and libraries and installs none of them) and how it differs from Windows (no
self-update, sessions not encrypted). The Windows download does not install a native Linux game. The Linux runtime
notes inherited from the engine's original project describe TotK tests; they are not Splatoon 3 gameplay
certification.

When Vulkan selects Mesa's llvmpipe software renderer, the engine draws into temporary uncompressed
textures and copies the blocks back into 2D compressed textures. This avoids a fragment shader crash
observed on Mesa 26.0.8 and 26.3.1 ([#29](https://github.com/CyriacFR/Kalamar/issues/29)).
Leave `KLM_BLOCK_VIEWS` unset for automatic selection. Forcing it to `1` bypasses the workaround.
Software rendering can still take minutes per frame during loading.

See [memory-limited launches and software rendering](linux-memory.md) for constrained systems.

The launcher port comes from the community [coffeecode3d Linux branch](https://github.com/coffeecode3d/Kalamar/tree/linux),
merged here for 0.6.0. The rest of this page is the manual engine build, for those who build the game without the
wizard. The upstream requests are [Linux support #8](https://github.com/CyriacFR/Kalamar/issues/8) and
[build instructions #12](https://github.com/CyriacFR/Kalamar/issues/12).

## Requirements

- An x86-64 Linux system whose CPU has AVX2 and FMA (the default build; the engine's building notes say how to build
  for an older CPU), a graphical desktop session and a Vulkan 1.3-capable driver. Install the driver for the actual
  GPU, including the matching Vulkan ICD; development headers alone do not provide a graphics driver.
- Linux 6.7 or later for the runtime's asynchronous write tracking. The runtime falls back to reporting untracked
  memory when the required userfaultfd/PAGEMAP_SCAN facilities are unavailable, which can increase upload work.
  Containers and WSL may impose additional restrictions even with a new kernel.
- Clang, lld, Ninja, a C/C++ development toolchain, pkg-config, Git and Python 3.12 or later with venv/pip support.
- Development files for Vulkan, SDL3, Opus, libvpx and zstd, plus static libstdc++ for the game's link.
- The .NET 10 SDK to build the native Linux shader translator (the Windows translator executable cannot be used).
  shaderc (`glslc`) and SPIR-V Tools (`spirv-val`) build and check the runtime's own shaders.

For example, Ubuntu 26.04 provides the native compiler and library packages below. These are build dependencies,
not an installation of the game or a tested full-game configuration. Older distributions may not package SDL3.

```sh
sudo apt install clang lld ninja-build build-essential pkg-config python3-venv \
    libvulkan-dev libsdl3-dev libopus-dev libvpx-dev libzstd-dev zlib1g-dev glslc spirv-tools
```

Install the .NET 10 SDK separately for your distribution, and check `dotnet --list-sdks`. Arch package names and
additional backend details are in [the engine's Linux notes](../engine/docs/building.md#linux-in-progress).
The builder uses the system Vulkan Memory Allocator header where available; otherwise it fetches its pinned,
hash-checked header as described there.

## Prepare your own inputs

The manual path starts with ExeFS and RomFS already extracted from your own base game merged with your own matching
update. The upstream target is `splatoon3-v1201` (12.0.1). An unmerged base, another
update version, or only the base game's ExeFS is not that target. The generator checks the module hashes before
lifting. Keep all inputs and outputs private and out of commits.

The ExeFS directory must contain `main`, `sdk`, `rtld` and `main.npdm`. The RomFS directory must contain `romfs.bin`
and its matching `index.json` in the engine's format: the one the engine's extraction tool (`tools/extract.py`) writes,
since the build refuses an index that does not record a verified extraction. See
"Building Splatoon 3" in [the engine's building notes](../engine/docs/building.md) for that input contract. Extraction
and update merging are separate from the commands below; the install wizard of the Linux launcher does them for you.

Experimental support for a newer game version must use its own target, matching inputs and work directory. A
Windows gameplay result does not establish that target's Linux compatibility.

## Build and run manually

The default build targets Vulkan 1.3. For the experimental Vulkan 1.2 path, add `--vulkan12` to
the `tools/build_game.py` command below and use a separate build directory for both tools.
Keep the current development headers. The driver needs the usual renderer features and
`VK_KHR_dynamic_rendering`, `VK_KHR_synchronization2`, `VK_KHR_maintenance4`,
`VK_KHR_format_feature_flags2`, `VK_EXT_extended_dynamic_state`, `VK_EXT_extended_dynamic_state2`
and `VK_EXT_subgroup_size_control`. Run `--probe-vkdevice` and `--probe-vkexec` before playing.
To check the linked binary on Linux with binutils and the Vulkan registry installed, run
`python3 tests/vk12_dispatch_test.py --binary /path/to/splat3` from `engine/`.

From a checkout of this repository, enter `engine/`. These commands use POSIX paths and build Linux binaries; they
do not run the Windows executable through Wine.

```sh
cd engine
python3 -m venv .venv
.venv/bin/python -m pip install capstone==5.0.9 lz4==4.4.5 numpy==2.5.4

exefs_dir=/absolute/path/to/your/merged-exefs
romfs_dir=/absolute/path/to/your/merged-romfs
work_dir="$PWD/build/splatoon3-linux"

.venv/bin/python recomp/gen.py --target splatoon3-v1201 \
    --exefs "$exefs_dir" --out "$work_dir/lift"
.venv/bin/python tools/build_xlate.py --out "$work_dir/build"
.venv/bin/python tools/build_game.py --version splatoon3-v1201 \
    --gen "$work_dir/lift" --out "$work_dir/build" \
    --exefs "$exefs_dir" --romfs "$romfs_dir" --profile "$work_dir/userdata/profile"

cd "$work_dir/build"
./splat3 --selftest
./splat3 --probe-vkdevice
./splat3
```

The shader-translator build uses the included vendor sources and restores its .NET dependencies. It writes
`totk_xlate` and its identity beside the game; keep both. Splatoon 3 builds shaders during play: the TotK shader
preparation step does not apply.
`kalamar.ini` beside the executable controls the runtime, including the existing `low_memory` setting. Its effects
depend on the GPU, driver and scene; measure memory and frame times on Linux before choosing a value.

Run graphics probes and the game in the logged-in desktop session. Do not guess or replace another session's
display variables. A headless shell may have no present-capable Vulkan queue even when the driver is installed.

## What is verified

Splatoon 3 on Linux has not been verified by the maintainers: nobody has built the native game, the shader
translator or these commands end to end on Linux for this page. The Linux backend was tested by the engine's
original project with its own game only (see the engine's Linux notes). Bare-metal Linux, Steam Deck, GPU
presentation, controls, audio and gameplay are unverified for Splatoon 3, and the package list above was not
installed from scratch.

For the launcher, CI runs its Rust tests and clippy on Linux as on Windows, and the release workflow builds the
AppImage. Contributors have opened its window on Ubuntu (WSL2 and a native install) and played one private match
with an experimental 12.0.0 build (in [#63](https://github.com/CyriacFR/Kalamar/pull/63)); a full 12.0.1 install by
the wizard and a match on Linux are still unreported. Please report one in
[#8](https://github.com/CyriacFR/Kalamar/issues/8).

For a report, give the distribution, kernel, desktop/session type, GPU/driver, game target and the first failing
command. Distinguish a missing dependency, failed build, failed Vulkan-device probe and gameplay failure. Use
[the bug report form](../SUPPORT.md); do not attach game files, keys, generated C, saves or game screenshots.
