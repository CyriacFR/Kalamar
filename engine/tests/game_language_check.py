"""Check every launcher game language against the runtime's eight-byte guest value."""
import os
from pathlib import Path
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
ui = (root / "launcher/src/gameLang.ts").read_text(encoding="utf-8")
choices = re.findall(r'\bcode:\s*"([^"]+)"', ui)
if not choices or len(set(choices)) != len(choices):
    raise ValueError("Expected a nonempty list of unique game language codes")
if any(not code.isascii() or len(code) > 8 for code in choices):
    raise ValueError("Game language codes must fit in eight ASCII bytes")

source = (root / "engine/runtime/ov_system.c").read_text(encoding="utf-8")
start = source.index('static const char *switch_language(')
end = source.index('\nstatic void ov_oe_initialize(', start)
harness = r'''
#include <assert.h>
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define rt_fatal(...) abort()
typedef struct { uint64_t x[1]; } Cpu;
static const char *selected;
static const char *cfg_get(const char *key) { return !strcmp(key, "TOTK_LANG") ? selected : NULL; }
static const char *plat_user_locale(void) { return "en-US"; }
static void ret_x(Cpu *c, uint64_t x) { c->x[0] = x; }

/* LANGUAGE_FUNCTIONS */
static void check(const char *choice, const char *expected) {
    selected = choice;
    assert(!strcmp(ov_language(), expected));
    Cpu c = {0};
    ov_desired_language(&c);
    char bytes[8] = {0};
    memcpy(bytes, expected, strlen(expected));
    assert(!memcmp(&c.x[0], bytes, sizeof bytes));
}
int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) check(argv[i], argv[i]);
    check("zh-CN", "zh-Hans");
    check("zh-TW", "zh-Hant");
    printf("%d language choices and two aliases passed\n", argc - 1);
    return 0;
}
'''

with tempfile.TemporaryDirectory() as tmp:
    c = Path(tmp) / "languages.c"
    exe = Path(tmp) / ("languages.exe" if os.name == "nt" else "languages")
    c.write_text(harness.replace("/* LANGUAGE_FUNCTIONS */", source[start:end]), encoding="utf-8")
    subprocess.run([os.environ.get("CC", "clang"), "-Wall", "-Wextra", "-Werror", "-O2",
                    str(c), "-o", str(exe)], check=True)
    subprocess.run([str(exe), *choices], check=True)
