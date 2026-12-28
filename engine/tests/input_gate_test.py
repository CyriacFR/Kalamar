"""Late input core ownership and lead."""
import os
from pathlib import Path
import subprocess
import tempfile

runtime = Path(__file__).resolve().parents[1] / "runtime"
obj = (runtime / "nvn_api_obj.c").read_text()
source = r"""
#include <assert.h>
#include <stdint.h>
#include <string.h>
#define VSYNC_HZ 60ull
#define RT_TOTK 0
typedef int win_t;
typedef int PlatMutex;
#define PLAT_MUTEX_INIT 0
static void plat_mutex_lock(PlatMutex *m) { assert(!*m); *m=1; }
static void plat_mutex_unlock(PlatMutex *m) { assert(*m); *m=0; }
static int first, queued;
static int input_first_active(void) { return first; }
static int cfg_bool(const char *key) { return strcmp(key,"TOTK_FRAME_QUEUE") ? 1 : queued; }
#define PERF_PACE 0
static uint64_t perf_begin(void) { return 0; }
static void perf_end(int kind, uint64_t start) { (void)kind; (void)start; }
static int held = 1, releases, slept, yielding;
static uint64_t now;
static uint64_t kern_now_ns(void) { assert(held); return now; }
static int kern_core_away(void) { assert(held); held=0; releases++; return 1; }
static void kern_core_back(int *away) { assert(*away && !held); held=1; }
#define NVN_BLOCKING() __attribute__((cleanup(kern_core_back))) int away = kern_core_away()
static void plat_sleep_ms(uint32_t ms) {
    assert(!held && ms); slept++; now += ms * 1000000ull;
}
static void plat_yield(void) { assert(held); yielding++; now += 100000; }
"""
source += obj[obj.index("static void sleep_until("):obj.index("// Low-latency pacing")]
source += obj[obj.index("enum { LL_FRAMES"):obj.index("// NVNwindowAcquireTextureResult")]
source += r"""
int main(void) {
    const uint64_t period=33333334;
    uint64_t work[LL_FRAMES]={33000000,15000000,16000000};
    assert(input_work_estimate(work,2,period)==33000000);
    assert(input_work_estimate(work,3,period)==16000000);
    work[3]=33000000;
    assert(input_work_estimate(work,8,period)==33000000);
    sleep_until(0,1);
    sleep_until(900000,1);
    assert(held && !releases && !slept && yielding==9);
    sleep_until(6600000,1);
    assert(held && releases==1 && slept==1 && now==6600000 && yielding==26);
    const win_t window = 0;
    const uint64_t fast = 1000000000ull / VSYNC_HZ, slow = 2000000000ull / VSYNC_HZ;
    for (first=0; first<=1; first++) {
        ll_present(&window, now, now, slow);
        if (first) nvn_frame_drawn();
        uint64_t before = now;
        nvn_input_gate();
        assert(!li.live && !late_input() && now==before && ll.free_at>now);
        ll_present(&window, now, now, fast);
        assert(late_input());
        if (first) nvn_frame_drawn();
        nvn_input_gate();
        now += 3000000;
        if (first) nvn_frame_drawn();
        ll_present(&window, now, now, fast);
        assert(li.live);
        if (first) nvn_frame_drawn();
        before = now;
        nvn_input_gate();
        assert(now>before && now-before<2*fast && held);
        ll_present(&window, now, now, slow);
        before = now;
        nvn_input_gate();
        assert(!li.live && now==before && ll.free_at>now);
    }
    queued = 1;
    ll_present(&window, now, now, fast);
    assert(!late_input() && !li.live);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / ("pacing.exe" if os.name == "nt" else "pacing")
    subprocess.run([os.environ.get("CC", "clang"), "-std=c11", "-Wall", "-Wextra",
                    "-Werror", "-O2", "-x", "c", "-", "-o", str(exe)], input=source, text=True, check=True)
    subprocess.run([str(exe)], check=True)
print("Late input core ownership and lead passed")
