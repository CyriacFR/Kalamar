"""Exercise the runtime driver query and 2D block-view defaults without a GPU."""
import os
from pathlib import Path
import subprocess
import tempfile

runtime = Path(__file__).resolve().parents[1] / "runtime"
caps = (runtime / "vk_caps.c").read_text()
texture = (runtime / "vk_texture.c").read_text()
query = caps[caps.index("void vk_caps_driver("):caps.index("\n}", caps.index("void vk_caps_driver(")) + 2]
start = texture.index("    if (bv2d < 0)")
decision = texture[start:texture.index("\n    }", start) + 6]
source = r"""
#include <assert.h>
#include <string.h>
#include <stdlib.h>
#include <vulkan/vulkan.h>
static struct { int amd, amd_sc, amd_win, mesa, llvmpipe, intel_igpu_win; } vk_caps;
static VkDriverId driver;
static const char *info, *setting;
static void properties(VkPhysicalDevice p, VkPhysicalDeviceProperties2 *props) {
    (void)p;
    VkPhysicalDeviceDriverProperties *drv = props->pNext;
    drv->driverID = driver;
    strcpy(drv->driverInfo, info);
}
#define vkGetPhysicalDeviceProperties2 properties
#define cfg_get(key) setting
#define rt_knob(key, def) atoi(setting ? setting : (def))
static void rt_log(const char *fmt, ...) { (void)fmt; }
""" + query + r"""
static int views(VkDriverId id, const char *description, const char *override) {
    driver = id;
    info = description;
    setting = override;
    vk_caps_driver(VK_NULL_HANDLE);
    int bv2d = -1;
""" + decision + r"""
    return bv2d;
}
int main(void) {
    assert(!views(VK_DRIVER_ID_MESA_LLVMPIPE, "", NULL));
    assert(views(VK_DRIVER_ID_MESA_LLVMPIPE, "", "1"));
    assert(views(VK_DRIVER_ID_MESA_RADV, "", NULL));
    assert(views(VK_DRIVER_ID_INTEL_OPEN_SOURCE_MESA, "", NULL));
    assert(views(VK_DRIVER_ID_MESA_NVK, "", NULL));
    assert(!views(VK_DRIVER_ID_AMD_PROPRIETARY, "AMD proprietary shader compiler", NULL));
    assert(views(VK_DRIVER_ID_AMD_PROPRIETARY, "LLPC", NULL));
    assert(!views(VK_DRIVER_ID_NVIDIA_PROPRIETARY, "", "0"));
}
"""
with tempfile.TemporaryDirectory() as folder:
    src = Path(folder) / "views.c"
    exe = src.with_suffix(".exe")
    src.write_text(source)
    subprocess.run([os.environ.get("CC", "clang"), "-std=c11", "-Wall", "-Werror",
                    str(src), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("Vulkan 2D block views: 8 scenarios passed")
