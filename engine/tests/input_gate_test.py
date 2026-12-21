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
#define LL_FRAMES 16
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
source += obj[obj.index("static uint64_t input_work_estimate("):obj.index("static void li_lead(")]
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
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / ("pacing.exe" if os.name == "nt" else "pacing")
    subprocess.run([os.environ.get("CC", "clang"), "-std=c11", "-Wall", "-Wextra",
                    "-Werror", "-O2", "-x", "c", "-", "-o", str(exe)], input=source, text=True, check=True)
    subprocess.run([str(exe)], check=True)
print("Late input core ownership and lead passed")
