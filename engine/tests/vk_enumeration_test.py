"""Compile the runtime enumeration function against a scripted Vulkan driver."""
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
source = (root / "runtime/vk_device.c").read_text()
start = source.index("static VkResult enumerate_devices(")
end = source.index("\nstatic int pick_device(", start)
harness = r"""
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
typedef int VkResult;
typedef void *VkInstance;
typedef void *VkPhysicalDevice;
#define VK_SUCCESS 0
#define VK_INCOMPLETE 5
#define VK_ERROR_OUT_OF_HOST_MEMORY -1
#define VK_ERROR_INITIALIZATION_FAILED -3
#define VK_NULL_HANDLE NULL
static int scenario, calls;
static VkResult vkEnumeratePhysicalDevices(VkInstance inst, uint32_t *n, VkPhysicalDevice *pd) {
    (void)inst;
    calls++;
    if (scenario == 0) return -3; /* Count fails without touching its output. */
    if (!pd) { *n = scenario == 1 ? 0 : 2; return VK_SUCCESS; }
    if (scenario == 2) return -3; /* Fill fails, count still holds capacity. */
    if (scenario == 3 || (scenario == 4 && calls == 2)) return VK_INCOMPLETE;
    pd[0] = (void *)(uintptr_t)1;
    pd[1] = scenario == 5 ? NULL : (void *)(uintptr_t)2;
    return VK_SUCCESS;
}
"""
checks = r"""
int main(void) {
    const int results[] = {-3, 0, -3, 5, 0, -3, 0};
    const int expected_calls[] = {1, 1, 2, 8, 4, 2, 2};
    for (scenario = 0; scenario < 7; scenario++) {
        uint32_t n = 99;
        VkPhysicalDevice *pd = (void *)(uintptr_t)99;
        calls = 0;
        assert(enumerate_devices(NULL, &n, &pd) == results[scenario]);
        assert(calls == expected_calls[scenario]);
        if (scenario == 4 || scenario == 6) {
            assert(n == 2 && pd[0] && pd[1]);
            free(pd);
        } else {
            assert(n == 0 && pd == NULL);
        }
    }
}
"""
with tempfile.TemporaryDirectory() as folder:
    src = Path(folder) / "enumeration.c"
    exe = Path(folder) / ("enumeration.exe" if os.name == "nt" else "enumeration")
    src.write_text(harness + source[start:end] + checks)
    compiler = os.environ.get("CC", "clang")
    subprocess.run([compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
                    str(src), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("Vulkan enumeration: 7 driver scenarios passed")
