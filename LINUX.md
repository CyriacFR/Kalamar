# Experimental Linux launcher

This port builds on [the Linux launcher by coffeecode3d](https://github.com/coffeecode3d/Kalamar/tree/linux) and targets Kalamar 0.4.0 on x86-64.

**Nothing of the game is in this repository or in the AppImage.** You need your own copy of Splatoon 3 and its 12.0.1
update, dumped from your own console, with your console's keys — see the upstream
[README](README.md) and [docs/getting-started.md](docs/getting-started.md). The launcher builds the game on your PC
from those files.


## The AppImage

The AppImage contains the launcher. The installer builds the game locally from your own files.

```sh
chmod +x Kalamar_0.4.0_amd64.AppImage
./Kalamar_0.4.0_amd64.AppImage
```

The launcher keeps its data in `$XDG_DATA_HOME/dev.kalamar.launcher` (`~/.local/share/dev.kalamar.launcher`), or in
`KALAMAR_DATA` when that is set. For a throwaway profile, set `KALAMAR_APPDATA` as the contributors' guide says.

## What the port changes

- **Build tools on Linux are the system's**, as the engine documents in
  [engine/docs/building.md](engine/docs/building.md#linux-in-progress): `clang`, `lld`, `llvm-ar`, `ninja`, `make`,
  `python3` (3.14+, with `venv`; the engine tools use the standard library's `compression.zstd`), `git`, the .NET 10 SDK, and the SDL3, Opus, libvpx, Zstandard and Vulkan development
  packages. The launcher installs none of them: the plan lists what is missing with the package names to install, and
  the wizard stops with that list rather than changing your system.
- **Python** is a virtual environment in the install folder (`work/venv`), from the system's `python3`, with the pinned
  packages of `tools/requirements-installer.txt` from PyPI.
- **hactool and the shader translator** are built from the engine sources on first install (`build_hactool.py`,
  `build_xlate.py`), since the prebuilt pair the Windows launcher carries is a Windows binary. This is why Git and the
  .NET 10 SDK are required. The release workflow can bundle Linux prebuilts later without changing the wizard.
- **Paths and names**: `build/splat3` and `xlate/totk_xlate` (no `.exe`), POSIX steps, data under XDG directories.
- **Base game files**: the wizard accepts an NSP or an XCI cartridge image for the base game (the secure partition's
  NCAs); the 12.0.1 update is an NSP (an 11.2.0 or 11.3.0 install is offered the 12.0.1 update by the launcher).
- **System integration**: process groups (cancelling the wizard kills the whole build tree), `/proc` scans for "is the
  game running" and "another launcher instance", `xdg-open` for folders, `nice` for low-priority builds.
- **Community sessions**: the login tokens of a server (`online/<id>/session.dat` in the data folder) are not encrypted
  here (on Windows they are, with DPAPI); the file is readable and writable by your user only (mode 0600). Whoever can
  read your files as you, or a backup of them, can use the session until you log out.
- **Self-update** stays off in this build (no update repository is named): update by downloading the new AppImage.

## Requirements (Arch, as an example)

```sh
sudo pacman -S --needed clang lld llvm ninja make gcc python git dotnet-sdk \
    sdl3 opus libvpx zstd vulkan-headers vulkan-icd-loader pkgconf
```

On Debian/Ubuntu the equivalents are `clang lld llvm ninja-build make gcc g++ python3 python3-venv git dotnet-sdk-10.0
libsdl3-dev libopus-dev libvpx-dev libzstd-dev libvulkan-dev pkg-config`. Python must be 3.14 or later. Fedora keeps the
static C++ library the game links in a package of its own, `libstdc++-static`.

The wizard's plan names what is missing, and asks only for what its remaining steps use: an installed game that is up to
date needs none of it. `llvm-ar` may be the system's `ar` instead; the libraries are looked for with `pkg-config`.

Build on a distribution with a glibc version no newer than the target system. WebKitGTK 4.1 is bundled.
The GStreamer plugins are not: without the base set (`gst-plugins-base`,
`gstreamer1.0-plugins-base` on Debian/Ubuntu) the launcher works, and WebKit reports that `appsink` is missing.

The game needs Linux 6.7 or later (its write watch uses `userfaultfd` write protection with `PAGEMAP_SCAN`), a Vulkan
1.3 driver, and about 15 GB free during the first install.

## Building the launcher and the AppImage

```sh
cd launcher
npm ci                      # or pnpm install
npx tauri build --bundles appimage
# the file is in src-tauri/target/release/bundle/appimage/
```

To run the wizard without its window (useful on a headless machine, or to keep the full log):

```sh
cd launcher/src-tauri
cargo run --example install_headless -- --plan \
  --dir "$HOME/Kalamar" --base <base.nsp> --update <12.0.1 update.nsp> --keys <prod.keys>
# then without --plan to install, adding --jobs N or --stop-before compile if wanted
```

The keys file is only passed to the tools by path; the example never opens it.

For development:

```sh
cd launcher
npm run dev:mock            # the interface alone, on made-up data
KALAMAR_APPDATA=/tmp/kalamar-dev npx tauri dev
cd src-tauri && cargo test --lib
```

## Frame rate

Splatoon 3 ships at 30 fps in the hub and menus and 60 in matches. The engine has a `fps60` patch set for 11.3.0 that
switches the game's own 60 fps mode on for those screens as well — normal speed, verified at 60.0 fps in the hub — and
the `fps_limit` setting (`kalamar.ini`, or Esc › Display in the game) chooses it: **60** enables the set, **30** turns
it off. Above 60 the engine needs the real-time frame step, which this game has no patch for yet, so higher limits are
reduced to 60 and the log says so.

The patch comes from the public Switch patch set by theboy181 (switch-ptchtxt-mods) and was re-verified here against
11.3.0. Treat frame-rate patches as offline features: a server cannot see a client's render rate, but a modified game
is outside what community servers promise.

## Upscalers: FSR 4.1 / FSR 3.1

The `upscaler` row (Esc › Display, or `upscaler` in `kalamar.ini`) takes `fsr4`, `fsr3`, `fsr` and `bilinear` —
upstream dropped the `dlss`/`dlaa` choices in 0.3.5, because on this game they loaded NVIDIA's NGX but no frame was
processed. `fsr4` and `fsr3` hand the frame to AMD's FidelityFX runtime through the `ffx` API instead of the spatial
FSR 1 pass: the engine gives it the game's 1080p picture, the scene depth, per-pixel camera motion vectors and a
Halton sub-pixel jitter, and gets back the window-sized picture. The vectors come from the game's own camera block
(Splatoon 3's per-frame block in constant bank c3: view-projection at `+0x30`, near/far at `+0xe0`), reprojected
through the scene depth, so moving geometry follows the camera. Sharpness follows the `sharpness` row.

The runtime is **not bundled**. The engine loads it at run time from next to the executable:

- Windows: `amd_fidelityfx_loader_vk.dll` plus `amd_fidelityfx_upscaler_vk.dll` from AMD's FidelityFX SDK (MIT).
  The loader picks the effect DLL and both may be shipped with the game.
- Linux: AMD publishes no official Vulkan runtime for FSR's temporal upscaler, so `amd_fidelityfx_upscaler_vk.so`
  has to be supplied — a community build such as fsr4-vk — for the same description type AMD's 4.1.x providers use.
  Put it beside `splat3`, or point `KLM_FSR4=/path/to/amd_fidelityfx_upscaler_vk.so` at it (environment only: the
  path is a machine detail, not a setting). These builds mix GPL-3 code and extracted model weights, which is why the
  AppImage does not carry one; the engine only `dlopen`s what the user put there.
- Without the file the log names the path it looked for once, and the present falls back to FSR 1 (picking 4.1 or 3.1
  is never worse than FSR 1). The row stays selectable: the runtime is read at start, so adding the file needs a
  restart.

The provider needs `VK_EXT_descriptor_buffer`; the device enables it when the driver reports it. Measured on an RX 6900
XT at 1080p → 1440p in the hub: 60.0 fps with a 53 fps 1% low, GPU at 44 %, no ghosting while walking or turning
(per-object vectors for self-moving characters are the next quality step; FSR's own history handles them as camera
motion today).

The DLAA path (`dlaa = 1` in `kalamar.ini`, NVIDIA's NGX from `nvngx_dlss.dll` on Windows or
`libnvidia-ngx-dlss.so.<version>` on Linux) is still in the engine but not offered in the row; on Splatoon 3 it loaded
NGX without processing a frame, which is why upstream removed those choices.


## Verification limits

The Linux launcher has reached the welcome screen in a virtual display. A complete installation and update with version 12.0.1 still need testing. The separate native runtime tests used 12.0.0.
