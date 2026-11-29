# Native Linux validation report

An integrated development checkout was tested on Ubuntu 26.04 under WSL2, kernel 6.18.33.1, with Clang 21.1.8,
SDL 3.4.2, .NET SDK 10.0.115 and Python 3.14. The dependency packages in the [Linux guide](linux.md) were installed.
The checkout combined
the experimental 12.0.0 target in [PR #27](https://github.com/CyriacFR/Kalamar/pull/27), Vulkan enumeration handling
in [PR #25](https://github.com/CyriacFR/Kalamar/pull/25), updated texture probe fixtures in
[PR #26](https://github.com/CyriacFR/Kalamar/pull/26), the system-archiver fallback in
[PR #30](https://github.com/CyriacFR/Kalamar/pull/30), and debug-messenger ordering in
[PR #31](https://github.com/CyriacFR/Kalamar/pull/31). This does not establish that unmodified `main` builds that
target, or that the documented 11.3.0 target has passed Linux gameplay tests.

The native x86-64 ELF game and native Linux shader translator built successfully. CPU differential checks,
runtime self-tests, configuration, loader, kernel and texture checks passed. Shader translation passed 32 test
shaders from a private TotK probe census; this is shared-runtime coverage, not complete Splatoon shader coverage.
With Vulkan validation enabled, memory/format checks and graphics/compute execution probes passed without errors,
including readbacks and asynchronous write tracking. Repository content, language, links, settings, environment
names and Linux packaging tests also passed.

This WSL installation exposes only llvmpipe software Vulkan, despite having a GPU bridge device. Loading the
Splatoon 3 test range reproducibly crashes in a llvmpipe shader worker, outside guest code. Ubuntu's Mesa 26.0.8
and a separately built Mesa 26.3.1 both reproduced the crash. Track this in
[issue #29](https://github.com/CyriacFR/Kalamar/issues/29). Passing small graphics probes does not establish working
gameplay. No completed Linux tutorial, hub or test-range session, input/audio result, or gameplay performance
measurement is claimed. Hardware Vulkan, bare-metal Linux, Steam Deck and the launcher/AppImage remain untested.
