# Experimental Linux launcher

This port builds on [the Linux launcher by coffeecode3d](https://github.com/coffeecode3d/Kalamar/tree/linux) and targets x86-64.

**Nothing of the game is in this repository or in the AppImage.** You need your own copy of Splatoon 3 and its 12.0.1
update, dumped from your own console, with your console's keys — see the upstream
[README](README.md) and [docs/getting-started.md](docs/getting-started.md). The launcher builds the game on your PC
from those files.


## The AppImage

A release on the [releases page](https://github.com/CyriacFR/Kalamar/releases) carries `Kalamar_<version>_amd64.AppImage`
beside the Windows programs, and `SHA256SUMS`. Download both into a folder containing nothing else and run the commands
below there. The AppImage contains the launcher. The installer builds the game locally from your own files.

```sh
sha256sum -c --ignore-missing SHA256SUMS
chmod +x Kalamar_*_amd64.AppImage
./Kalamar_*_amd64.AppImage
```

The AppImage is not covered by the release's signature (the signed manifest lists the Windows programs the Windows
launcher updates itself with): `SHA256SUMS` only tells you that the download is the file of the release.

The launcher keeps its data in `$XDG_DATA_HOME/dev.kalamar.launcher` (`~/.local/share/dev.kalamar.launcher`), or in
`KALAMAR_DATA` when that is set. For a throwaway profile, set `KALAMAR_APPDATA` as the contributors' guide says.

## What the port changes

- **Build tools on Linux are the system's**, as the engine documents in
  [engine/docs/building.md](engine/docs/building.md#linux-in-progress): `clang`, `lld`, `llvm-ar`, `ninja`, `make`,
  `python3` (3.14+, with `venv`; the engine tools use the standard library's `compression.zstd`), `git`, the .NET 10 SDK, and the SDL3, Opus, libvpx, Zstandard and Vulkan development
  packages. The launcher installs none of them: the plan lists what is missing with the package names to install, and
  the wizard stops with that list rather than changing your system.
- **Python** is a virtual environment in the install folder (`work/venv`), from the system's `python3`, with the pinned
  packages of `tools/requirements-installer.txt` from PyPI. pip installs only wheels whose SHA-256 the launcher
  carries (`--require-hashes`, `installer/portable.rs`), as the Windows wizard checks each download.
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
- **Self-update** does not exist on Linux, even in a release build: the release's signed manifest lists Windows
  programs, which a Linux launcher must not install in place of itself. Update by downloading the new AppImage.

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
`gstreamer1.0-plugins-base` on Debian/Ubuntu) the launcher can open, and WebKit reports that `appsink` is missing.

The game needs Linux 6.7 or later (its write watch uses `userfaultfd` write protection with `PAGEMAP_SCAN`), a Vulkan
1.3 driver, and about 15 GB free during the first install.

## Building the launcher and the AppImage

```sh
cd launcher
npm ci
npx tauri build --bundles appimage
# the file is in src-tauri/target/release/bundle/appimage/
```

Without FUSE (a container, some CI runners), set `APPIMAGE_EXTRACT_AND_RUN=1` for the build. The release workflow
(`.github/workflows/release.yml`) builds the release's AppImage this way on Ubuntu 24.04, and CI runs the launcher's
Rust tests and clippy on Linux (`.github/workflows/launcher.yml`).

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
KALAMAR_DATA=/tmp/kalamar-dev npx tauri dev
cd src-tauri && cargo test --lib
```

## Checking the launcher in WSL2

Use a checkout in your Ubuntu home directory with Linux Node 24, Rust 1.97.1 and the
[Tauri Linux prerequisites](https://v2.tauri.app/start/prerequisites/).
For a headless check, install `xvfb`, `xauth` and `dbus-daemon`. From the repository root run

```sh
cd launcher
npm ci
npm run test:ui
npm run build
(cd src-tauri && cargo test --locked --lib -- --test-threads=2)
APPIMAGE_EXTRACT_AND_RUN=1 NO_STRIP=true npx tauri build --debug --bundles appimage
export KALAMAR_DATA="$(mktemp -d)"
APPIMAGE_EXTRACT_AND_RUN=1 GDK_BACKEND=x11 WEBKIT_DISABLE_DMABUF_RENDERER=1 \
  timeout 20 xvfb-run -a dbus-run-session -- src-tauri/target/debug/bundle/appimage/*.AppImage
```

The timer stops the launcher after 20 seconds. With WSLg, omit `timeout 20 xvfb-run -a`
to inspect the window. These checks need no game files and cover launcher startup only.
