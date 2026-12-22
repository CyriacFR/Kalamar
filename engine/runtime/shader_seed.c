// The list --prepare-shaders works through when tools/prepare_shaders.py left none (Splatoon 3): every shader program of
// the user's own game files that a match or a Salmon Run shift can draw with, each with the bind state the game draws it
// with. It is read at run time and written next to the pipeline cache; nothing of it is in this source.
//
// Programs come in two containers. A BNSH file (magic "BNSH", its own offsets) sits inside .bfsha, .esetb.byml and layout
// archives, and in main; an agl package (.sharcb, magic "BAHS") holds records <code offset in the pool u64, control size
// u32 (0x880 or 0x88c), offset of the control section from the record i32>. tools/shader_census.py reads the same two.
//
// The bind state (GfxShaderAnswers) is not in the files. Measured on the 2,886 variants recorded over eleven matches and
// shifts of 12.0.1: all textures 2D and all vertex inputs and outputs float gives 95.5% of them; with vertex input 6 of the
// Shader/ programs, the bone indices, as unsigned integers, 99.8%. The rest are translated at their first draw.
//
// Left out: story mode (Mission), the event packages (SAND, the Eve shader pack) and the debug packages, about a fifth of
// the programs; those matches never drew with them. They too are translated at their first draw.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zstd.h>

#include "fs.h"
#include "gfx.h"
#include "host.h"
#include "platform/platform.h"
#include "restbl.h"

#define CONTROL 0x880
#define CONTROL_MAGIC 0x98761234u
#define MAX_RAW (512ull << 20)

typedef struct {
    GfxSeed *out;
    ZSTD_DCtx *z;
    int prio, uber, depth;
    unsigned bad;                    // containers or files that do not read as expected
} Walk;

static uint32_t u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t u64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static int inside(uint64_t at, uint64_t size, uint64_t n) { return at <= n && size <= n - at; }

static void program(Walk *w, const uint8_t *control, const uint8_t *code, uint64_t room) {
    static const int8_t stages[6] = {GFX_STAGE_VS, GFX_STAGE_FS, -1, -1, -1, GFX_STAGE_CS};   // the control section's ids
    uint32_t c1 = u32(control + 0x700), len = u32(control + 0x704), id = u32(control + 0x714);
    int stage = id < 6 ? stages[id] : -1;
    if (u32(control) != CONTROL_MAGIC || stage < 0 || !len || len > room || c1 > len) return;
    GfxShaderAnswers a = {0};
    memset(a.tex_type, GFX_TEX_2D, sizeof a.tex_type);
    if (stage == GFX_STAGE_VS && w->uber) a.attr_type[6] = GFX_TYPE_UINT;
    for (int i = 0; stage == GFX_STAGE_CS && i < 3; i++) {
        uint32_t l = u32(control + 0x748 + 4 * i);
        a.local[i] = (uint16_t)(l ? l : 1);
    }
    gfx_shader_seed_add(w->out, stage, control, code, len, &a, w->prio);
}

static void bnsh(Walk *w, const uint8_t *p, uint64_t n) {
    if (n < 136 || memcmp(p + 96, "grsc", 4)) { w->bad++; return; }
    uint32_t count = u32(p + 124);
    uint64_t var = u64(p + 128);
    if (!inside(var, (uint64_t)count * 64, n)) { w->bad++; return; }
    for (uint32_t i = 0; i < count; i++) {
        uint64_t prog = u64(p + var + (uint64_t)i * 64 + 16);
        if (!inside(prog, 56, n)) { w->bad++; return; }
        static const uint8_t at[3] = {8, 40, 48};   // vertex, fragment, compute
        for (int s = 0; s < 3; s++) {
            uint64_t o = u64(p + prog + at[s]);
            if (!o) continue;
            if (!inside(o, 32, n)) { w->bad++; return; }
            uint64_t ctl = u64(p + o + 8), code = u64(p + o + 16);
            uint32_t code_n = u32(p + o + 24), ctl_n = u32(p + o + 28);
            if (!inside(ctl, ctl_n, n) || !inside(code, code_n, n)) { w->bad++; return; }
            if (ctl_n >= CONTROL) program(w, p + ctl, p + code, code_n);   // shorter: the SDK's utility programs
        }
    }
}

static void sharcb(Walk *w, const uint8_t *p, uint64_t n) {
    if (n < 32) { w->bad++; return; }
    uint64_t start = u32(p + 20), pool_n = u32(p + 24), pool = u32(p + 28);
    if (start < 32 || start > pool || !inside(pool, pool_n, n)) { w->bad++; return; }
    for (uint64_t r = (start + 3) & ~3ull; r + 16 <= pool; r += 4) {   // a record is known by its size word
        uint32_t size = u32(p + r + 8);
        if (size != 0x880 && size != 0x88c) continue;
        uint64_t code = u64(p + r);
        int64_t ctl = (int64_t)r + (int32_t)u32(p + r + 12);
        if (code >= pool_n || ctl < (int64_t)start || (uint64_t)ctl + CONTROL > pool) continue;
        program(w, p + ctl, p + pool + code, pool_n - code);
    }
}

static void visit(Walk *w, const uint8_t *p, size_t n);

static void member(const char *name, const uint8_t *data, size_t size, void *ctx) {
    (void)name;
    visit(ctx, data, size);
}

static void visit(Walk *w, const uint8_t *p, size_t n) {
    if (n < 32 || w->depth > 5) return;
    w->depth++;
    if (u32(p) == ZSTD_MAGICNUMBER) {
        unsigned long long raw = ZSTD_getFrameContentSize(p, n);
        uint8_t *b = raw && raw < MAX_RAW ? malloc((size_t)raw) : NULL;   // the two error values are above MAX_RAW
        size_t got = b ? ZSTD_decompressDCtx(w->z, b, (size_t)raw, p, n) : 0;   // these files use no dictionary
        if (b && got == raw) visit(w, b, got);
        else if (raw) w->bad++;
        free(b);
    } else if (!memcmp(p, "SARC", 4)) {
        if (!restbl_sarc_each(p, n, member, w)) w->bad++;
    } else if (!memcmp(p, "BAHS", 4)) {
        sharcb(w, p, n);
    } else {
        for (const uint8_t *q = p, *end = p + n; end - q >= 32 && (q = memchr(q, 'B', (size_t)(end - q) - 31));) {
            if (memcmp(q, "BNSH\0\0\0\0", 8)) { q++; continue; }
            uint64_t size = u32(q + 28), left = (uint64_t)(end - q);
            if (size > left) w->bad++, size = 8;
            else bnsh(w, q, size);
            q += size < 8 ? 8 : size;
        }
    }
    w->depth--;
}

static int starts(const char *s, const char *with) { return !strncmp(s, with, strlen(with)); }

// The order a file's programs are prepared in: 0 what every match draws, 1 effects, 2 Salmon Run; the engine's own
// packages (4,900 programs, 200 of them drawn with, half of the driver's time for all) are only translated; -1 not at all.
static int file_prio(const char *path) {
    if (strstr(path, ".debug.") || strstr(path, "StaffCredit")) return -1;
    if (starts(path, "Shader/")) return strstr(path, ".Eve.") ? -1 : starts(path, "Shader/Hoian_UBER.") ? 0 : GFX_SEED_TRANSLATE_ONLY;
    if (starts(path, "Layout/")) return 0;
    if (starts(path, "Effect/static.")) return 1;
    if (starts(path, "Effect/Coop.")) return 2;
    return starts(path, "Lib/") ? GFX_SEED_TRANSLATE_ONLY : -1;
}

static uint8_t *read_row(PlatFile *f, uint64_t i, size_t *n) {
    uint64_t off, size;
    if (!romfs_entry(i, &off, &size) || !size || size > MAX_RAW) return NULL;
    uint8_t *b = malloc((size_t)size);
    if (b && plat_file_pread(f, b, (uint32_t)size, off) != (int64_t)size) free(b), b = NULL;
    *n = (size_t)size;
    return b;
}

int shader_seed_write(const char *dir) {
    uint64_t t0 = plat_now_ms();
    fs_init();
    PlatFile *f = plat_file_open(romfs_image_path());
    Walk w = {.out = gfx_shader_seed_open(dir), .z = ZSTD_createDCtx()};
    int ok = f && w.out && w.z;
    uint64_t rows = romfs_file_count(), files = 0;
    size_t n = 0;
    for (w.prio = 0; ok && w.prio <= GFX_SEED_TRANSLATE_ONLY; w.prio++) {
        for (uint64_t i = 0; i < rows; i++) {
            const char *path = romfs_entry(i, NULL, NULL);
            if (!path || file_prio(path) != w.prio) continue;
            uint8_t *b = read_row(f, i, &n);
            w.uber = starts(path, "Shader/");
            if (b) visit(&w, b, n), files++;
            else w.bad++;
            free(b);
        }
        if (w.prio) continue;
        ldr_load(rt_config()->exefs);   // main carries the programs of the game's own text and movie drawing
        const RtLoaded *m = ldr_module(0);
        w.uber = 0;
        visit(&w, (const uint8_t *)(uintptr_t)m->base, (size_t)m->size);
    }
    ZSTD_freeDCtx(w.z);
    if (f) plat_file_close(f);
    size_t programs = 0;
    if (w.out) ok &= gfx_shader_seed_close(w.out, &programs);
    printf("prepare-shaders: %zu programs in %llu game files (%u not readable), %llu ms\n", programs,
           (unsigned long long)files, w.bad, (unsigned long long)(plat_now_ms() - t0));
    fflush(stdout);
    return ok && programs;
}
