"""Check accumulated world time without a game or a graphics device."""
import os
from pathlib import Path
import subprocess
import tempfile


def main():
    path = Path(__file__).resolve().parents[1] / "runtime" / "frame_rate.c"
    rate = path.read_text(encoding="utf-8")
    start = rate.index("static void world_clock(")
    end = rate.index("void frame_step_present(", start)
    src = r"""
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#define RT_TOTK 0
#define STEP_MAX_S (1.0 / 15.0)
#define rt_log(...) ((void)0)
static int player_pos(float xyz[3]) { (void)xyz; return 0; }
static _Atomic int64_t world_us = -1;
static uint64_t presents;
static int step_word;
""" + rate[start:end] + r"""
int main(void) {
    world_clock(1.0, 0);
    if (world_us != 0) return 1;
    int64_t ns = 0;
    const int periods[] = {33333333, 16666667, 8333333, 11111111};
    for (int j = 0; j < 4; j++) {
        step_word = j >= 2;
        for (int frame = 1; frame <= 18000; frame++) {
            double step = periods[j] * 1e-9;
            world_clock(step_word ? 0.0 : step, step_word ? step : 0.0);
            ns += periods[j];
            if (fabs((double)world_us - ns / 1000.0) > 0.50001) {
                fprintf(stderr, "period %d ns, frame %d: expected %.3f us, got %lld\n",
                        periods[j], frame, ns / 1000.0, (long long)world_us);
                return 2;
            }
            if (!j && frame == 3 && world_us != 100000) return 3;
        }
    }
    step_word = 0;
    world_clock(1.0, 0);
    return fabs((double)world_us - (ns / 1000.0 + STEP_MAX_S * 1e6)) > 0.50001;
}
"""
    with tempfile.TemporaryDirectory() as temp:
        exe = Path(temp) / ("clock.exe" if os.name == "nt" else "clock")
        subprocess.run([os.environ.get("CC", "clang"), "-std=c11", "-Wall", "-Wextra",
                        "-Werror", "-O2", "-x", "c", "-", "-o", str(exe)],
                       input=src, text=True, check=True)
        subprocess.run([str(exe)], check=True)
    print("World clock accumulation passed")


if __name__ == "__main__":
    main()
