"""Release before present."""
import os
from pathlib import Path
import subprocess
import tempfile

runtime = Path(__file__).resolve().parents[1] / "runtime"
backend = (runtime / "vk_backend.c").read_text()
source = r"""
#include <assert.h>
#include <stdint.h>
typedef void tex_t;
static uint64_t r_value_done, r_submit_done, r_presents_done;
"""
source += backend[backend.index("enum { RI_SUBMIT"):backend.index("#define RQ_CAP")]
source += backend[backend.index("static void replay_completed("):backend.index("static void replay_main(")]
source += r"""
int main(void) {
    uint64_t queued=1;
    ReplayItem release = {.kind=RI_RELEASE};
    ReplayItem submit = {.kind=RI_SUBMIT, .submit_no=1, .value=1};
    ReplayItem present = {.kind=RI_PRESENT, .value=2};
    replay_completed(&submit);
    for (int i=0; i<300; i++) replay_completed(&release);
    assert(r_presents_done < queued && r_value_done==1 && r_submit_done==1);
    replay_completed(&present);
    assert(r_presents_done==queued && r_value_done==2);
    queued++;
    replay_completed(&release);
    assert(r_presents_done < queued && r_value_done==2 && r_submit_done==1);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / ("pacing.exe" if os.name == "nt" else "pacing")
    subprocess.run([os.environ.get("CC", "clang"), "-std=c11", "-Wall", "-Wextra",
                    "-Werror", "-O2", "-x", "c", "-", "-o", str(exe)], input=source, text=True, check=True)
    subprocess.run([str(exe)], check=True)
print("Release before present passed")
