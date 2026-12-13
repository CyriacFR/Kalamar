"""Run a native Linux game in a verified memory scope, optionally with private Mesa."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

MIB = 1024 ** 2
MAX = 3700 * MIB
HIGH = 3200 * MIB


def scope():
    for line in Path("/proc/self/cgroup").read_text().splitlines():
        if line.startswith("0::/"):
            return Path("/sys/fs/cgroup") / line[4:]
    raise SystemExit("A cgroup v2 memory controller is required.")


def verify(group, no_swap=False):
    limit = (group / "memory.max").read_text().strip()
    if not limit.isdecimal() or not 0 < int(limit) <= MAX:
        raise SystemExit("RAM limit unavailable. Refusing to launch outside the memory scope.")
    if no_swap:
        try:
            swap_limit = (group / "memory.swap.max").read_text().strip()
            swap_used = (group / "memory.swap.current").read_text().strip()
        except OSError as err:
            raise SystemExit("Cannot verify swap accounting for this scope.") from err
        if swap_limit != "0" or swap_used != "0":
            raise SystemExit("The requested zero-swap scope is unavailable.")
        print("Game scope swap disabled", file=sys.stderr, flush=True)
    print(f"Game scope RAM limit: {int(limit) / MIB:.0f} MiB", file=sys.stderr, flush=True)


def environment(software, handheld=False):
    env = os.environ.copy()
    # Linux already demand-pages the mapped heap. Keep the runtime's full mapping.
    env.update(KLM_LOW_MEMORY="1", KLM_HEAP_COMMIT="full", KLM_TEX_RELEASED_MIB="16",
               KLM_OUTPUT_RES="1280x720", KLM_RENDER_SCALE="25", KLM_SHADOW_RES="256",
               KLM_UPSCALER="bilinear", MALLOC_ARENA_MAX="2")
    # The translator pool otherwise retains two children after warmup, and
    # prewarming can temporarily start up to 16. Keep explicit user settings.
    for key in ("KLM_XLATE_PROCS", "KLM_PREWARM_XLATE", "KLM_LIB_PREBUILD_THREADS"):
        env.setdefault(key, "1")
    if handheld:
        env.update(KLM_OPERATION_MODE="handheld", KLM_WINDOW_SIZE="1280x720", KLM_FULLSCREEN="0")
    if software:
        folder = software.resolve(strict=True)
        for filename in ("libvulkan.so.1", "libvulkan_lvp.so", "lvp_icd.json"):
            if not (folder / filename).is_file():
                raise SystemExit(f"Missing private Mesa file: {folder / filename}")
        if ":" in str(folder) or ";" in str(folder) or "$" in str(folder):
            raise SystemExit("Choose a Mesa folder without path-list separators.")
        driver = json.loads((folder / "lvp_icd.json").read_text())["ICD"]["library_path"]
        if driver != "libvulkan_lvp.so":
            raise SystemExit("Expected the Mesa manifest to use the local libvulkan_lvp.so library name.")
        old = env.get("LD_LIBRARY_PATH")
        manifest = str(folder / "lvp_icd.json")
        env.update(LD_LIBRARY_PATH=str(folder) + (":" + old if old else ""),
                   VK_DRIVER_FILES=manifest, VK_ICD_FILENAMES=manifest,
                   KLM_GPU="vulkan", KLM_GPU_INDEX="0", KLM_GPU_NAME="llvmpipe",
                   KLM_BLOCK_VIEWS="0", KLM_BC_STANDINS="1", LP_NUM_THREADS="4")
    return env


def scope_options(no_swap):
    # Without swap, anonymous pages cannot be reclaimed. A lower soft limit
    # throttles every new allocation even while there is room below MAX.
    high = MAX if no_swap else HIGH
    options = ["-p", f"MemoryHigh={high}", "-p", f"MemoryMax={MAX}"]
    if no_swap:
        options.extend(["-p", "MemorySwapMax=0"])
    return options


def wait_with_memory_samples(child, group):
    """Return the exit code and highest paired sample for the whole scope."""
    peak = None
    while True:
        try:
            ram = int((group / "memory.current").read_text())
            swap = int((group / "memory.swap.current").read_text())
        except (OSError, ValueError):
            # Do not report partial accounting as a successful measurement.
            return child.wait(), None
        if peak is None or ram + swap > sum(peak):
            peak = ram, swap
        try:
            return child.wait(timeout=1), peak
        except subprocess.TimeoutExpired:
            continue


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--software", type=Path, metavar="MESA_DIR")
    parser.add_argument("--handheld", action="store_true",
                        help="Request handheld mode and a 1280x720 window, including on builds without resolution patches.")
    parser.add_argument("--no-swap", action="store_true",
                        help="Disable swap for this test scope. Memory pressure may terminate the game.")
    parser.add_argument("--in-scope", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("game", type=Path)
    parser.add_argument("args", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    if not sys.platform.startswith("linux"):
        parser.error("This helper requires Linux.")
    import resource
    game = args.game.resolve(strict=True)
    if not args.in_scope:
        runner = shutil.which("systemd-run")
        if not runner:
            raise SystemExit("Install systemd-run and start a systemd user session.")
        os.execv(runner, [runner, "--user", "--scope", "--quiet", *scope_options(args.no_swap),
                          "--", sys.executable, str(Path(__file__).resolve()),
                          "--in-scope", *sys.argv[1:]])
    group = scope()
    verify(group, args.no_swap)
    with subprocess.Popen([str(game), *args.args], env=environment(args.software, args.handheld)) as child:
        status, peak = wait_with_memory_samples(child, group)
    if peak is None:
        print("Combined RAM and swap sampling unavailable", file=sys.stderr)
    else:
        ram, swap = peak
        print(f"Highest sampled scope RAM + swap: {ram + swap} bytes "
              f"({ram / MIB:.1f} MiB RAM + {swap / MIB:.1f} MiB swap)", file=sys.stderr)
    rss = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss
    print(f"Child peak RSS: {rss / 1024:.1f} MiB", file=sys.stderr)
    for key in ("memory.peak", "memory.swap.peak", "memory.events"):
        path = group / key
        if path.exists():
            value = path.read_text().strip()
            if key != "memory.events":
                value = f"{int(value) / MIB:.1f} MiB"
            print(f"{key}: {value}", file=sys.stderr)
    return status if status >= 0 else 128 - status


if __name__ == "__main__":
    sys.exit(main())
