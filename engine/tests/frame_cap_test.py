"""Fixed-step frame cap and input clock."""
import os
from pathlib import Path
import subprocess
import tempfile

runtime = Path(__file__).resolve().parents[1] / "runtime"
obj = (runtime / "nvn_api_obj.c").read_text()
rate = (runtime / "frame_rate.c").read_text()
source = r"""
#include <assert.h>
#include <stdint.h>
#include <math.h>
#include <stdatomic.h>
#define LIMIT_MIN_HZ 30
#define LIMIT_MAX_HZ 240
typedef struct { int interval; } win_t;
static int realtime, limit_hz=30;
static int frame_step_realtime(void) { return realtime; }
static void frame_limit_live(void) {}
static double gfx_window_refresh_hz(void) { return 60; }
static _Atomic int64_t world_us;
"""
source += rate[rate.index("uint64_t frame_step_cap_ns("):rate.index("// The frame rate the limit gives")]
source += obj[obj.index("#define VSYNC_HZ"):obj.index("// MacNativeGames nvn_pace")]
source += "static void advance(double step) { int64_t w=world_us;\n"
source += rate[rate.index("    static double remainder_us;"):rate.index("void frame_step_present(")]
source += r"""
int main(void) {
    win_t win={1};
    uint64_t period=present_period(&win);
    assert(period==33333334);
    for(int i=1;i<=1500;i++) {
        advance(period*1e-9);
        if(i%3==0) assert(world_us>=i/3*100000 && world_us<=i/3*100000+1);
    }
    win.interval=3;
    assert(present_period(&win)==50000000);
    realtime=1;
    assert(present_period(&win)==period);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / ("pacing.exe" if os.name == "nt" else "pacing")
    subprocess.run([os.environ.get("CC", "clang"), "-std=c11", "-Wall", "-Wextra",
                    "-Werror", "-O2", "-x", "c", "-", "-o", str(exe)], input=source, text=True, check=True)
    subprocess.run([str(exe)], check=True)
print("Fixed-step frame cap and input clock passed")
