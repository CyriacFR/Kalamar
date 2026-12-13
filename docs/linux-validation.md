# Native Linux validation report

An integrated development checkout was tested on Ubuntu 26.04 under WSL2, kernel 6.18.33.1, with Clang 21.1.8,
SDL 3.4.2, .NET SDK 10.0.115 and Python 3.14. The dependency packages in the [Linux guide](linux.md) were installed.
The checkout combined
the experimental 12.0.0 target in [PR #27](https://github.com/CyriacFR/Kalamar/pull/27), Vulkan enumeration handling
in [PR #25](https://github.com/CyriacFR/Kalamar/pull/25), updated texture probe fixtures in
[PR #26](https://github.com/CyriacFR/Kalamar/pull/26), the system-archiver fallback in
[PR #30](https://github.com/CyriacFR/Kalamar/pull/30), and debug-messenger ordering in
[PR #31](https://github.com/CyriacFR/Kalamar/pull/31). All gameplay results below apply to that local 12.0.0
target. The launcher and the 12.0.1 game build were outside this test.

The native x86-64 ELF game and native Linux shader translator built successfully. CPU differential checks,
runtime self-tests, configuration, loader, kernel and texture checks passed. Shader translation passed 32 test
shaders from a private TotK probe census; this is shared-runtime coverage, not complete Splatoon shader coverage.
With Vulkan validation enabled, memory/format checks and graphics/compute execution probes passed without errors,
including readbacks and asynchronous write tracking. Repository content, language, links, settings, environment
names and Linux packaging tests also passed.

## Software rendering and gameplay

This WSL installation exposed only llvmpipe software Vulkan. Loading the test range crashed a shader worker on
Mesa 26.0.8 and 26.3.1 ([issue #29](https://github.com/CyriacFR/Kalamar/issues/29)). A standalone draw reproduced
the crash when rendering directly into a block view of a compressed texture. The integration build used
[PR #45](https://github.com/CyriacFR/Kalamar/pull/45) to render through a temporary image instead. A separate
[lighting fix](https://github.com/CyriacFR/Kalamar/pull/48) restored the black plaza scene.

The following runs used handheld mode, a virtual X11 display, four llvmpipe workers and disabled swap.
Memory is the Linux control group's peak for the game and its child processes. The plaza used the 3700 MiB
limit from [PR #46](https://github.com/CyriacFR/Kalamar/pull/46). The tutorial and range used a local 3800 MiB
limit and experimental upload allocation changes.

| Test | Frames | Peak RAM | Observed result |
| --- | ---: | ---: | --- |
| Plaza startup | 174 | 3209.8 MiB | Player, buildings and stairs visible |
| Fresh profile | 4212 | 3449.1 MiB | Character and companion creation, camera reset, movement and swim lesson |
| Range | 318 | 2415.2 MiB | Scene rendered and the game read virtual motion samples |

All three runs reported zero shader failures, validation errors and skipped draws. The fresh profile used
[PR #50](https://github.com/CyriacFR/Kalamar/pull/50) for live commands during timed replay. The range camera
did not reliably return to its starting view after opposite mouse movements. A separate audio capture contained
non-silent stereo samples, with a dummy output device.

Software rendering often ran near one frame per second. These short tests leave tutorial completion, sustained
memory use, physical controllers, audible output, hardware Vulkan, bare-metal Linux and Steam Deck unverified.
