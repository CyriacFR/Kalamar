"""Exercise the runtime's actual frame summary with synthetic intervals."""
from pathlib import Path
import os
import subprocess
import tempfile

engine = Path(__file__).resolve().parents[1]
src = (engine / "runtime/perf.c").read_text(encoding="utf-8")
chunk = src[src.index("#define FT_BINS"):src.index("static void ft_report")]
test = r"""
#include <stdint.h>
#include <stdio.h>
#include <assert.h>
#include <string.h>
#define PERF_N 8
""" + chunk + r"""
static void feed(uint64_t duration, unsigned n) {
    for(unsigned j=0;j<n;j++) {
        ft.frames++;
        ft_sample(duration);
    }
}
int main(void) {
    (void)summary_t0;
    assert(ft_low_ns()==0);
    feed(16666667,120);
    assert(ft_low_ns()==16750000);
    feed(204864600000ull,1);
    assert(ft_low_ns()==16750000);
    memset(&ft,0,sizeof ft);
    feed(1000000,4);
    feed(204864600000ull,1);
    assert(ft_low_ns()==204864600000ull);
    printf("5 frames including a 204864.6 ms stall: %.3f fps low\n",1e9/ft_low_ns());
    memset(&ft,0,sizeof ft);
    feed(1000000,598);
    feed(500000000,2);
    feed(300000000,2);
    feed(600000000,2);
    feed(900000000,1);
    assert(ft_low_ns()==300000000);
    memset(&ft,0,sizeof ft);
    feed(256000000,234);
    feed(272045500000ull,1);
    assert(ft.nslow==235 && ft_low_ns()==256000000 && ft.slow[0]==272045500000ull);
    memset(&ft,0,sizeof ft);
    feed(255999999,1);
    assert(ft.nslow==0 && ft_low_ns()==256000000);
    puts("frame summary tests passed");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / ("frametime.exe" if os.name == "nt" else "frametime")
    subprocess.run([os.environ.get("CC", "clang"), "-std=c11", "-Wall", "-Wextra",
                    "-Werror", "-O2", "-x", "c", "-", "-o", str(exe)],
                   input=test, text=True, check=True)
    subprocess.run([str(exe)], check=True)
