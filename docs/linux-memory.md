# Run with a memory limit

From `engine/`, in a Linux desktop session with a systemd user manager and cgroup v2 memory
accounting, use the path to your own game executable. Omit the probe argument to play.

```sh
python3 tools/linux_low_memory.py /path/to/splat3 --probe-vkdevice
```

By default this requests a 3200 MiB reclaim threshold and verifies a 3700 MiB hard limit for the launch scope.
Linux can reclaim memory, swap or terminate the game under pressure. Back up your save before testing.
The helper reduces the released texture cache to 16 MiB and requests lower resolution on builds
with resolution patches. It reports peak charged memory when available. Dedicated VRAM, desktop
and WSL overhead have separate budgets. Shared pages can be charged to a different scope.

The helper defaults to one shader translator, one prewarm worker and one library builder.
Explicit worker settings take precedence. To try handheld mode with a 1280x720 window and
check whether the game can run without swap, use a disposable profile and run

```sh
python3 tools/linux_low_memory.py --handheld --no-swap /path/to/splat3 --profile /path/to/test-profile
```

Both options are independent. The window size does not guarantee a particular render resolution.
With `--no-swap`, the helper checks the scope's swap limit and current usage before launch.
It sets the reclaim threshold to the same 3700 MiB as the hard limit. Without swap, Linux can spend a long time trying to reclaim anonymous pages at the lower threshold while the game still has room to grow. Linux may terminate the game if it cannot reclaim enough memory.

The helper samples RAM and swap together about once per second for the whole scope, including
child processes. Short spikes can fall between samples. The separate RAM and swap peaks can
occur at different times, so adding them can overstate the simultaneous footprint.

For diagnostics without a compatible GPU, a trusted local Mesa installation can render on the CPU.
On Ubuntu x86-64 with the Vulkan loader and Mesa Vulkan drivers installed, prepare a private directory
from matching distribution packages. LLVM and other shared dependencies must remain available.

```sh
mkdir -p "$HOME/.local/share/kalamar/mesa-cpu"
cp -L /usr/lib/x86_64-linux-gnu/libvulkan.so.1 /usr/lib/x86_64-linux-gnu/libvulkan_lvp.so \
    /usr/share/vulkan/icd.d/lvp_icd.json "$HOME/.local/share/kalamar/mesa-cpu/"
python3 tools/linux_low_memory.py --software "$HOME/.local/share/kalamar/mesa-cpu" /path/to/splat3 --probe-vkexec
```

This mode uses Vulkan internally. Software rendering can take minutes per frame during loading.
The driver selection and memory settings apply only to this launch.
