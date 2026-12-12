"""Check the 1.2 device resolver and optionally audit a linked Linux executable."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile
from xml.etree import ElementTree

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--binary", type=Path)
parser.add_argument("--registry", type=Path, default=Path("/usr/share/vulkan/registry/vk.xml"))
args = parser.parse_args()
runtime = Path(__file__).resolve().parents[1] / "runtime"
device = (runtime / "vk_device.c").read_text()
start = device.index("Vk12Dispatch vk12;")
resolver = device[start:device.index("\n#endif", start)]
source = r"""
#include <assert.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "vk12_dispatch.h"
static int count, fail_at;
static void stub(void) {}
static PFN_vkVoidFunction resolve(VkDevice device, const char *name) {
    (void)device;
    size_t n = strlen(name);
    assert(n > 3);
    assert(!strcmp(name + n - 3, "KHR") || !strcmp(name + n - 3, "EXT"));
    return ++count == fail_at ? NULL : stub;
}
#define vkGetDeviceProcAddr resolve
#define rt_log(...) ((void)0)
""" + resolver + r"""
int main(void) {
    assert(load_vk12(VK_NULL_HANDLE));
    int total = count;
    assert(total >= 20);
    for (fail_at = 1; fail_at <= total; ++fail_at) {
        count = 0;
        assert(!load_vk12(VK_NULL_HANDLE));
        assert(count == fail_at);
    }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    src = Path(tmp) / "dispatch.c"
    exe = src.with_suffix(".exe")
    src.write_text(source)
    subprocess.run([os.environ.get("CC", "clang"), "-Wall", "-Wextra", "-Werror", "-std=c11",
                    "-I", str(runtime), str(src), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("Vulkan 1.2 resolver and missing-command checks passed")

if args.binary:
    xml = ElementTree.parse(args.registry)
    newer = {cmd.attrib["name"] for feature in xml.findall("feature")
             if "vulkan" in feature.get("api", "").split(",") and float(feature.get("number")) >= 1.3
             for cmd in feature.findall("require/command")}
    if "vkCmdBeginRendering" not in newer:
        raise SystemExit("Vulkan registry does not include 1.3 commands")
    symbols = subprocess.check_output(["nm", "-Du", str(args.binary)], text=True)
    imports = {line.split()[-1].split("@")[0] for line in symbols.splitlines() if line.strip()}
    if "vkCreateDevice" not in imports or imports & newer:
        raise SystemExit(f"Unexpected Vulkan imports: {sorted(imports & newer)}")
    print("No direct imports from Vulkan 1.3 or later")
