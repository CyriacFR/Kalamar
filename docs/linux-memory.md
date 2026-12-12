# Run with a memory limit

From `engine/`, in a Linux desktop session with a systemd user manager and cgroup v2 memory
accounting, use the path to your own game executable. Omit the probe argument to play.

```sh
python3 tools/linux_low_memory.py /path/to/splat3 --probe-vkdevice
```

This requests a 3200 MiB reclaim threshold and verifies a 3700 MiB hard limit for the launch scope.
Linux can reclaim memory, swap or terminate the game under pressure. Back up your save before testing.
The helper reduces the released texture cache to 16 MiB and requests lower resolution on builds
with resolution patches. It reports peak charged memory when available. Dedicated VRAM, desktop
and WSL overhead have separate budgets. Shared pages can be charged to a different scope.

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
