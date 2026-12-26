#include "gl_replay.h"
#include "gfx_display_rect.h"
#include "spirv_outputs.h"
#include "host.h"
#include <stdlib.h>
#include "nvn_api.h"
#include <stdio.h>
#include <limits.h>
#include <string.h>

// glClipControl maps the guest's top row to GL storage row zero. Applying
// OriginUpperLeft to FragCoord would invert Y again relative to texelFetch.
// Leave the shared shader untouched, including for later Vulkan use.
static int fragment_origin(const uint32_t *code, size_t words, uint32_t **copy) {
    enum { OpExecutionMode = 16, OriginUpperLeft = 7, OriginLowerLeft = 8 };
    if (words < 5)
        return 0;
    for (size_t pos = 5; pos < words;) {
        unsigned count = code[pos] >> 16;
        if (!count || count > words - pos)
            return 0;
        if ((code[pos] & 0xffff) == OpExecutionMode && count == 3 && code[pos + 2] == OriginUpperLeft) {
            if (!*copy) {
                *copy = malloc(words * sizeof **copy);
                if (!*copy)
                    return 0;
                memcpy(*copy, code, words * sizeof **copy);
            }
            (*copy)[pos + 2] = OriginLowerLeft;
        }
        pos += count;
    }
    return 1;
}

void gl_program_fini(GlProgram *p) {
    for (unsigned i = 0; i < 2; i++)
        if (p->stage[i].constants)
            glDeleteBuffers(1, &p->stage[i].constants);
    if (p->host)
        glDeleteProgram(p->host);
    *p = (GlProgram){0};
}

static int link_stages(GlProgram *out, const prog_t *guest, const GfxShader *vs, const GfxShader *fs, int compute) {
    if (!out || !guest || !vs || gfx_shader_stage(vs) != (compute ? GFX_STAGE_CS : GFX_STAGE_VS) ||
        (!compute && (!fs || gfx_shader_stage(fs) != GFX_STAGE_FS)))
        return 0;
    if (compute && !SDL_GL_ExtensionSupported("GL_ARB_compute_shader"))
        return 0;
    int arb = SDL_GL_ExtensionSupported("GL_ARB_gl_spirv");
    if (!arb) {
        GLint major = 0, minor = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &major);
        glGetIntegerv(GL_MINOR_VERSION, &minor);
        if (major < 4 || (major == 4 && minor < 6))
            return 0;
    }
    PFNGLSPECIALIZESHADERARBPROC specialize =
        (PFNGLSPECIALIZESHADERARBPROC)SDL_GL_GetProcAddress(arb ? "glSpecializeShaderARB" : "glSpecializeShader");
    if (!specialize)
        return 0;
    GlProgram p = {.guest = guest, .serial = guest->serial, .host = glCreateProgram()};
    if (!p.host)
        return 0;
    p.compute = compute;
    for (unsigned i = 0; i < (compute ? 1u : 2u); i++) {
        const GfxShader *src = i ? fs : vs;
        GlStage *layout = &p.stage[i];
        if (gfx_shader_resources(src, GFX_RES_IMG, NULL))
            goto fail;
        layout->nssbo = gfx_shader_resources(src, GFX_RES_SSBO, &layout->ssbo);
        layout->nubo = gfx_shader_resources(src, GFX_RES_UBO, &layout->ubo);
        layout->ntexture = gfx_shader_resources(src, GFX_RES_TEX, &layout->texture);
        uint64_t words;
        const uint32_t *code = gfx_shader_spirv(src, &words);
        if (!code || !words || words > INT_MAX / 4)
            goto fail;
        GLuint shader = glCreateShader(compute ? GL_COMPUTE_SHADER : i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
        if (!shader)
            goto fail;
        uint32_t *patched = NULL;
        if (!compute && i == 0) {
            GfxShaderIo inputs[32];
            uint32_t missing = gfx_shader_inputs(fs, inputs) & ~gfx_shader_outputs(vs, NULL);
            for (unsigned j = 0; j < 32; j++)
                if ((missing >> j & 1) && inputs[j].packed)
                    missing &= ~(1u << j);
            if (missing) {
                patched = spirv_add_outputs(code, words, missing, inputs, &words);
                if (!patched || words > INT_MAX / 4) {
                    free(patched);
                    glDeleteShader(shader);
                    goto fail;
                }
            }
        } else if (!compute && !fragment_origin(code, words, &patched)) {
            free(patched);
            glDeleteShader(shader);
            goto fail;
        }
        if (patched)
            code = patched;
        glShaderBinary(1, &shader, GL_SHADER_BINARY_FORMAT_SPIR_V, code, (GLsizei)(words * 4));
        free(patched);
        if (glGetError() == GL_NO_ERROR)
            specialize(shader, "main", 0, NULL, NULL);
        GLint ok = 0;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (ok)
            glAttachShader(p.host, shader);
        glDeleteShader(shader);
        if (glGetError() != GL_NO_ERROR || !ok)
            goto fail;
    }
    glLinkProgram(p.host);
    GLint linked = 0;
    glGetProgramiv(p.host, GL_LINK_STATUS, &linked);
    if (glGetError() != GL_NO_ERROR || !linked)
        goto fail;
    GLint blocks = 0;
    glGetProgramiv(p.host, GL_ACTIVE_UNIFORM_BLOCKS, &blocks);
    for (GLint i = 0; i < blocks; i++) {
        GLint binding = -1, bytes = 0;
        glGetActiveUniformBlockiv(p.host, i, GL_UNIFORM_BLOCK_BINDING, &binding);
        glGetActiveUniformBlockiv(p.host, i, GL_UNIFORM_BLOCK_DATA_SIZE, &bytes);
        if ((unsigned)binding < sizeof p.uniform_bytes / sizeof p.uniform_bytes[0] && bytes > p.uniform_bytes[binding])
            p.uniform_bytes[binding] = bytes;
    }
    if (glGetError() != GL_NO_ERROR)
        goto fail;
    gl_program_fini(out);
    *out = p;
    return 1;
fail:
    gl_program_fini(&p);
    return 0;
}
int gl_program_link(GlProgram *out, const prog_t *guest, const GfxShader *vs, const GfxShader *fs) {
    return link_stages(out, guest, vs, fs, 0);
}
int gl_compute_link(GlProgram *out, const prog_t *guest, const GfxShader *cs) {
    return link_stages(out, guest, cs, NULL, 1);
}

static GLintptr offset(const pool_t *pool, uint64_t addr, uint64_t bytes) {
    uint64_t off = addr - (uintptr_t)pool->mem;
    return off > pool->size || bytes > pool->size - off ? -1 : (GLintptr)off;
}
void gl_pool_fini(GlPool *p) {
    if (p->buffer)
        glDeleteBuffers(1, &p->buffer);
    *p = (GlPool){0};
}
int gl_pool_init(GlPool *p, const pool_t *guest) {
    if (!p || p->buffer || !guest || !guest->mem || !guest->size || guest->size > PTRDIFF_MAX)
        return 0;
    glGenBuffers(1, &p->buffer);
    glBindBuffer(GL_COPY_WRITE_BUFFER, p->buffer);
    glBufferData(GL_COPY_WRITE_BUFFER, guest->size, guest->mem, GL_DYNAMIC_DRAW);
    if (glGetError() != GL_NO_ERROR) {
        gl_pool_fini(p);
        return 0;
    }
    p->guest = guest;
    p->uploaded = guest->size;
    return 1;
}
static int transfer(GlPool *p, uint64_t addr, uint64_t size, int upload) {
    if (!p || !p->buffer || !p->guest)
        return 0;
    GLintptr off = offset(p->guest, addr, size);
    if (off < 0)
        return 0;
    if (!size)
        return 1;
    if (upload) {
        glBindBuffer(GL_COPY_WRITE_BUFFER, p->buffer);
        glBufferSubData(GL_COPY_WRITE_BUFFER, off, size, p->guest->mem + off);
    } else {
        glBindBuffer(GL_COPY_READ_BUFFER, p->buffer);
        glGetBufferSubData(GL_COPY_READ_BUFFER, off, size, p->guest->mem + off);
    }
    if (glGetError() != GL_NO_ERROR)
        return 0;
    if (upload)
        p->uploaded += size;
    else
        p->downloaded += size;
    return 1;
}
int gl_pool_written(GlPool *p, uint64_t addr, uint64_t size) { return transfer(p, addr, size, 1); }
int gl_pool_read(GlPool *p, uint64_t addr, uint64_t size) { return transfer(p, addr, size, 0); }
static void write_channels(unsigned mask) { glColorMask(!!(mask & 1), !!(mask & 2), !!(mask & 4), !!(mask & 8)); }
static void write_targets(unsigned masks, int n) {
    for (int i = 0; i < n; i++) {
        unsigned m = masks >> (i * 4);
        glColorMaski(i, !!(m & 1), !!(m & 2), !!(m & 4), !!(m & 8));
    }
}
static void toggle(GLenum cap, int on) {
    if (on)
        glEnable(cap);
    else
        glDisable(cap);
}
typedef struct {
    GLenum type;
    unsigned bytes, normalized, integer, components;
} GlAttribute;
static GlAttribute attribute_format(unsigned fmt) {
    // NVN repeats the same 12 scalar encodings for R, RG, RGB and RGBA.
    static const GlAttribute base[] = {{GL_UNSIGNED_BYTE, 1, 1},
                                       {GL_BYTE, 1, 1},
                                       {GL_UNSIGNED_BYTE, 1, 0, 1},
                                       {GL_BYTE, 1, 0, 1},
                                       {GL_HALF_FLOAT, 2},
                                       {GL_UNSIGNED_SHORT, 2, 1},
                                       {GL_SHORT, 2, 1},
                                       {GL_UNSIGNED_SHORT, 2, 0, 1},
                                       {GL_SHORT, 2, 0, 1},
                                       {GL_FLOAT, 4},
                                       {GL_UNSIGNED_INT, 4, 0, 1},
                                       {GL_INT, 4, 0, 1}};
    GlAttribute a = {0};
    if (fmt >= NVN_FORMAT_R8 && fmt < NVN_FORMAT_R8 + 48) {
        unsigned index = fmt - NVN_FORMAT_R8;
        a = base[index % 12];
        a.components = 1 + index / 12;
    } else if (fmt >= 0x51 && fmt < 0x51 + 24) {
        // Scaled integer input converts to float without normalization.
        unsigned index = fmt - 0x51;
        static const GLenum types[] = {GL_UNSIGNED_BYTE, GL_BYTE, GL_UNSIGNED_SHORT, GL_SHORT, GL_UNSIGNED_INT, GL_INT};
        a.components = 1 + index / 6;
        a.type = types[index % 6];
        a.bytes = 1u << ((index % 6) / 2);
    } else if (fmt == NVN_FORMAT_RGB10A2 || fmt == NVN_FORMAT_RGB10A2_UI2F)
        return (GlAttribute){GL_UNSIGNED_INT_2_10_10_10_REV, 4, fmt == NVN_FORMAT_RGB10A2, 0, 4};
    else if (fmt == NVN_FORMAT_RGB10A2SN || fmt == NVN_FORMAT_RGB10A2_I2F)
        return (GlAttribute){GL_INT_2_10_10_10_REV, 4, fmt == NVN_FORMAT_RGB10A2SN, 0, 4};
    a.bytes *= a.components;
    return a;
}
static GLenum blend_factor(unsigned n) {
    if (n == NVN_BLEND_FUNC_ZERO)
        return GL_ZERO;
    if (n == NVN_BLEND_FUNC_ONE)
        return GL_ONE;
    if (n >= NVN_BLEND_FUNC_SRC_COLOR && n <= NVN_BLEND_FUNC_SRC_ALPHA_SATURATE)
        return GL_SRC_COLOR + n - NVN_BLEND_FUNC_SRC_COLOR;
    if (n >= NVN_BLEND_FUNC_CONSTANT_COLOR && n <= NVN_BLEND_FUNC_ONE_MINUS_CONSTANT_ALPHA)
        return GL_CONSTANT_COLOR + n - NVN_BLEND_FUNC_CONSTANT_COLOR;
    return GL_INVALID_ENUM;
}
static int bind_blend(const blend_st *s) {
    static const GLenum eq[] = {0, GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_MIN, GL_MAX};
    if (!s->eq_rgb || s->eq_rgb > 5 || !s->eq_a || s->eq_a > 5)
        return 0;
    GLenum sr = blend_factor(s->src_rgb), dr = blend_factor(s->dst_rgb);
    GLenum sa = blend_factor(s->src_a), da = blend_factor(s->dst_a);
    if (sr == GL_INVALID_ENUM || dr == GL_INVALID_ENUM || sa == GL_INVALID_ENUM || da == GL_INVALID_ENUM)
        return 0;
    glBlendFuncSeparatei(s->target, sr, dr, sa, da);
    glBlendEquationSeparatei(s->target, eq[s->eq_rgb], eq[s->eq_a]);
    return 1;
}
enum { GL_GUEST_STAGES = NVN_SHADER_STAGE_COMPUTE + 1 };
typedef struct {
    p_bind_buf uniform[GL_GUEST_STAGES][32];
    p_bind_buf storage[GL_GUEST_STAGES][16];
    GLint max_storage, alignment, uniform_alignment;
    uint64_t handles[GL_GUEST_STAGES][128];
    GLuint buffers[GL_GUEST_STAGES][32];
    GLuint tex_cache[64];
    GLenum tex_tgt_cache[64];
    uint32_t stale[GL_GUEST_STAGES];
    unsigned touched_units;
    unsigned dirty;
    int verify_bindings;
    int direct_ubo;
    void (*bind_tex_unit)(GLuint, GLuint);
    uint32_t groups[3];
    uint32_t base_instance;
    GLint max_units, max_ubos;
} GlBindings;

static int env_flag(const char *name) {
    const char *v = getenv(name);
    return v && v[0] == '1' && !v[1];
}

typedef struct {
    const GlPool *base;
    GlQueue *queue;
} GlMemory;
static GLintptr bind_range_id(GlMemory mem, GLenum target, uint64_t addr, uint64_t size, GLuint *id) {
    const GlPool *p = mem.base;
    if (offset(p->guest, addr, size) < 0) {
        if (!mem.queue || !mem.queue->resolve)
            return -1;
        p = mem.queue->resolve(addr, size);
        if (!p || !p->guest || !p->buffer)
            return -1;
    }
    GLintptr pos = offset(p->guest, addr, size);
    if (pos >= 0) {
        glBindBuffer(target, p->buffer);
        if (id)
            *id = p->buffer;
    }
    return pos;
}
static GLintptr bind_range(GlMemory mem, GLenum target, uint64_t addr, uint64_t size) {
    return bind_range_id(mem, target, addr, size, NULL);
}
static int apply_bindings(GlBindings *s, const GlProgram *program, const GlResources *res, GlMemory mem, GLuint empty,
                          const GLuint fallback[5], const float *zero) {
    for (unsigned i_stage = 0; i_stage < (program->compute ? 1u : 2u); i_stage++) {
        unsigned stage = program->compute ? NVN_SHADER_STAGE_COMPUTE : i_stage;
        const GlStage *layout = &program->stage[i_stage];
        for (size_t i = 0; i < layout->nssbo; i++) {
            const GfxShaderRes *r = layout->ssbo + i;
            int base = program->compute ? 0x310 : stage == NVN_SHADER_STAGE_VERTEX ? 0x110 : 0x510;
            int delta = 4 * r->handle - base;
            int uniform = program->compute && delta < 0 && delta >= -256;
            if (uniform)
                delta += 256;
            if (r->set || r->count != 1 || r->binding >= s->max_storage || r->cbuf_slot != 0 || delta < 0 ||
                delta >= 256 || delta % 16 || s->alignment <= 0)
                return 0;
            const p_bind_buf *a = uniform ? &s->uniform[stage][delta / 16] : &s->storage[stage][delta / 16];
            if (!a->size) {
                if (r->flags & 1) {
                    fprintf(stderr, "unbound writable storage stage %u index %d\n", stage, delta / 16);
                    return 0;
                }
                glBindBufferBase(GL_SHADER_STORAGE_BUFFER, r->binding, empty);
                continue;
            }
            GLuint id = 0;
            GLintptr off = bind_range_id(mem, GL_SHADER_STORAGE_BUFFER, a->addr, a->size, &id);
            if (off < 0 || off % s->alignment)
                return 0;
            glBindBufferRange(GL_SHADER_STORAGE_BUFFER, r->binding, id, off, a->size);
        }
        for (size_t i = 0; i < layout->nubo; i++) {
            const GfxShaderRes *r = layout->ubo + i;
            if (r->set || !r->binding || r->binding >= s->max_ubos || (unsigned)r->slot >= 32 || r->count > 1)
                return 0;
            // c0 contains driver data, c1 compiler constants, c2 handles.
            // The first user uniform buffer appears at shader bank 3.
            if (r->slot == 0) {
                uint8_t bank[0x650] = {0};
                unsigned base = program->compute ? 0x310 : stage ? 0x510 : 0x110;
                for (int table = 0; table <= program->compute; table++) {
                    for (int j = 0; j < 16; j++) {
                        const p_bind_buf *b = table ? &s->uniform[stage][j] : &s->storage[stage][j];
                        unsigned off = (table ? 0x210 : base) + 16 * j;
                        uint32_t bytes = b->size;
                        memcpy(bank + off, &b->addr, 8);
                        memcpy(bank + off + 8, &bytes, 4);
                    }
                }
                if (program->compute)
                    memcpy(bank + 0x200, s->groups, sizeof s->groups);
                else {
                    memcpy(bank + 0x610, &(float){2047.f}, 4);
                    memcpy(bank + 0x644, &s->base_instance, 4);
                }
                GLuint *driver = &s->buffers[stage][31];
                if (!*driver)
                    glGenBuffers(1, driver);
                glBindBuffer(GL_UNIFORM_BUFFER, *driver);
                glBufferData(GL_UNIFORM_BUFFER, 65536, zero, GL_STREAM_DRAW);
                glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof bank, bank);
                glBindBufferBase(GL_UNIFORM_BUFFER, r->binding, *driver);
                continue;
            }
            if (r->slot == 1) {
                glBindBufferBase(GL_UNIFORM_BUFFER, r->binding, layout->constants ? layout->constants : empty);
                continue;
            }
            if (r->slot < 3 || r->slot >= 21)
                return 0;
            unsigned slot = r->slot - 3;
            const p_bind_buf *a = &s->uniform[stage][slot];
            if (!a->size) {
                glBindBufferBase(GL_UNIFORM_BUFFER, r->binding, empty);
                continue;
            }
            GLuint src_id = 0;
            GLintptr src = bind_range_id(mem, GL_COPY_READ_BUFFER, a->addr, a->size, &src_id);
            if (src < 0 || a->size > 65536)
                return 0;
            // A short range cannot supply the zero tail of a larger shader block.
            if (s->direct_ubo && s->uniform_alignment > 0 && !(src % s->uniform_alignment) &&
                r->binding < sizeof program->uniform_bytes / sizeof program->uniform_bytes[0] &&
                program->uniform_bytes[r->binding] > 0 && a->size >= (unsigned)program->uniform_bytes[r->binding]) {
                glBindBufferRange(GL_UNIFORM_BUFFER, r->binding, src_id, src, a->size);
                s->stale[stage] |= 1u << slot;
                continue;
            }
            GLuint *u = &s->buffers[stage][slot];
            uint32_t bit = 1u << slot;
            if (!*u || (s->stale[stage] & bit)) {
                if (!*u)
                    glGenBuffers(1, u);
                glBindBuffer(GL_UNIFORM_BUFFER, *u);
                glBufferData(GL_UNIFORM_BUFFER, 65536, zero, GL_STREAM_DRAW);
                glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_UNIFORM_BUFFER, src, 0, a->size);
                s->stale[stage] &= ~bit;
            }
            glBindBufferBase(GL_UNIFORM_BUFFER, r->binding, *u);
        }
        for (size_t i = 0; i < layout->ntexture; i++) {
            const GfxShaderRes *r = layout->texture + i;
            if (r->set || r->binding >= s->max_units || (unsigned)r->slot >= 128 || r->separate || r->count > 1 ||
                (r->type != 3 && r->type != 4 && r->type != 5 && r->type != 0x103 && r->type != 0x105 &&
                 r->type != 0x503))
                return 0;
            GLenum target = r->type == 3       ? GL_TEXTURE_2D
                            : r->type == 5     ? GL_TEXTURE_CUBE_MAP
                            : r->type == 4     ? GL_TEXTURE_3D
                            : r->type == 0x105 ? GL_TEXTURE_CUBE_MAP_ARRAY
                                               : GL_TEXTURE_2D_ARRAY;
            uint64_t handle = s->handles[stage][r->slot];
            if (!handle && r->type == 0x503)
                return 0;
            GLuint image = fallback[r->type == 4       ? 4
                                    : r->type == 5     ? 3
                                    : r->type == 0x105 ? 2
                                                       : r->type == 3],
                   sampler = 0;
            int use_dsa = s->bind_tex_unit && !s->verify_bindings && r->binding < 64;
            if (!use_dsa)
                glActiveTexture(GL_TEXTURE0 + r->binding);
            if (handle) {
                unsigned tid = handle & 0xfffff, sid = (handle >> 20) & 0xfff;
                size_t j = 0;
                while (j < res->count && (res->combined[j].texture_id != tid || res->combined[j].sampler_id != sid))
                    j++;
                if (j == res->count) {
                    if (!mem.queue || !mem.queue->combined || !mem.queue->combined(tid, sid, target, &image, &sampler))
                        return 0;
                    s->tex_cache[0] = 0;
                } else {
                    if (res->combined[j].target != target)
                        return 0;
                    image = res->combined[j].texture;
                    sampler = res->combined[j].sampler;
                }
                if (s->verify_bindings && (!glIsTexture(image) || !glIsSampler(sampler)))
                    return 0;
            }
            if (use_dsa) {
                if (s->tex_cache[r->binding] != image || s->tex_tgt_cache[r->binding] != target) {
                    s->bind_tex_unit(r->binding, image);
                    s->tex_cache[r->binding] = image;
                    s->tex_tgt_cache[r->binding] = target;
                }
            } else {
                glBindTexture(target, image);
                if (r->binding < 64) {
                    s->tex_cache[r->binding] = image;
                    s->tex_tgt_cache[r->binding] = target;
                }
            }
            glBindSampler(r->binding, sampler);
            if (s->touched_units <= r->binding)
                s->touched_units = r->binding + 1;
        }
    }
    if (!s->bind_tex_unit || s->verify_bindings || s->touched_units > 64)
        glActiveTexture(GL_TEXTURE0);
    s->dirty = 0;
    return 1;
}
#ifdef GL_REPLAY_TEST
// Exercise the legacy binding path on a context where low units use direct state access.
int gl_test_high_unit(void) {
    GlBindings s = {0};
    glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &s.max_units);
    if (s.max_units <= 64)
        return 1;
    // A non-null pointer selects DSA. Unit 64 must still bypass it.
    s.bind_tex_unit = (void (*)(GLuint, GLuint))SDL_GL_GetProcAddress("glBindTextureUnit");
    if (!s.bind_tex_unit)
        return 1;
    GfxShaderRes r = {.binding = 64, .type = 3, .count = 1};
    GlProgram p = {.compute = 1, .stage = {{.texture = &r, .ntexture = 1}}};
    GLuint fallback[5] = {0};
    if (!apply_bindings(&s, &p, NULL, (GlMemory){0}, 0, fallback, NULL))
        return 0;
    GLint unit = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &unit);
    return unit == GL_TEXTURE0 && glGetError() == GL_NO_ERROR;
}
#endif
void gl_frame_fini(GlFrame *f) {
    glDeleteFramebuffers(1, &f->fb);
    glDeleteRenderbuffers(1, &f->depth);
    glDeleteTextures(1, &f->color);
    *f = (GlFrame){0};
}

int gl_frame_blit(const GlFrame *f, const tex_t *source, const int crop[4], int w, int h, int stretch) {
    if (!f || !f->valid || !source || f->serial != source->serial || f->level || f->layer || w <= 0 || h <= 0)
        return 0;
    int x = 0, y = 0, cw = f->width, ch = f->height, r[4];
    if (crop && (crop[2] || crop[3])) {
        x = crop[0];
        y = crop[1];
        cw = crop[2];
        ch = crop[3];
        if (x < 0 || y < 0 || cw <= 0 || ch <= 0 || x > f->width - cw || y > f->height - ch)
            return 0;
    }
    gfx_display_rect(cw, ch, w, h, stretch, r);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_RASTERIZER_DISCARD);
    write_channels(15);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, f->fb);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glDisable(GL_FRAMEBUFFER_SRGB);
    const GLfloat black[4] = {0, 0, 0, 1};
    glClearBufferfv(GL_COLOR, 0, black);
    // NVN row zero is at the top of the displayed image.
    glBlitFramebuffer(x, y, x + cw, y + ch, r[0], r[1] + r[3], r[0] + r[2], r[1], GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    return glGetError() == GL_NO_ERROR;
}

int gl_frame_present(const GlFrame *f, const tex_t *source, const int crop[4], SDL_Window *window, int stretch) {
    int w, h;
    return window && SDL_GL_GetCurrentWindow() == window && SDL_GetWindowSizeInPixels(window, &w, &h) &&
           gl_frame_blit(f, source, crop, w, h, stretch) && SDL_GL_SwapWindow(window);
}

static GlFrame *find_target(GlQueue *q, uint64_t serial, unsigned level, unsigned layer) {
    for (size_t i = 0; i < q->count; i++) {
        GlFrame *f = q->targets + i;
        if (f->serial == serial && f->level == level && f->layer == layer)
            return f;
    }
    return NULL;
}
uint64_t gl_targets_ver = 1;
static int gl_in_replay;
static int gl_use_tex_barrier;
static int gl_need_tex_barrier;
static GLuint gl_bound_fbo;
static GLuint gl_bound_depth_tex;

static SDL_FunctionPointer tex_barrier_fn(void) {
    static struct {
        SDL_GLContext ctx;
        SDL_FunctionPointer fn;
    } cached;
    SDL_GLContext ctx = SDL_GL_GetCurrentContext();
    if (!ctx || cached.ctx != ctx) {
        cached.ctx = ctx;
        GLint major = 0, minor = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &major);
        glGetIntegerv(GL_MINOR_VERSION, &minor);
        cached.fn = NULL;
        if (major > 4 || (major == 4 && minor >= 5) || SDL_GL_ExtensionSupported("GL_ARB_texture_barrier"))
            cached.fn = SDL_GL_GetProcAddress("glTextureBarrier");
        if (!cached.fn && SDL_GL_ExtensionSupported("GL_NV_texture_barrier"))
            cached.fn = SDL_GL_GetProcAddress("glTextureBarrierNV");
    }
    return cached.fn;
}

// Bound pending and reusable storage together. Charge at least RGBA8, and
// conservatively charge 16 bytes per pixel for other storage formats.
enum { RT_BUDGET = 64 * 1024 * 1024 };
static void rt_retire(GlQueue *q, int w, int h, GLenum fmt, GLuint tex) {
    if (!tex)
        return;
    size_t bpp = fmt == GL_RGBA8 || fmt == GL_SRGB8_ALPHA8 ? 4 : fmt == GL_RGBA16F ? 8 : 16;
    if (w <= 0 || h <= 0 || (size_t)w > RT_BUDGET / bpp / h) {
        glDeleteTextures(1, &tex);
        return;
    }
    size_t bytes = (size_t)w * h * bpp;
    while (q->recycled_count == sizeof q->recycled / sizeof *q->recycled || q->recycled_bytes > RT_BUDGET - bytes) {
        glDeleteTextures(1, &q->recycled[0].texture);
        q->recycled_bytes -= q->recycled[0].bytes;
        memmove(q->recycled, q->recycled + 1, --q->recycled_count * sizeof *q->recycled);
    }
    q->recycled[q->recycled_count++] = (typeof(*q->recycled)){w, h, fmt, tex, bytes, 0};
    q->recycled_bytes += bytes;
}
static GLuint rt_pool_take(GlQueue *q, int w, int h, GLenum fmt) {
    for (size_t i = q->recycled_count; i > 0; i--) {
        typeof(*q->recycled) *e = &q->recycled[i - 1];
        if (e->ready && e->width == w && e->height == h && e->format == fmt) {
            GLuint tex = e->texture;
            q->recycled_bytes -= e->bytes;
            q->recycled_count--;
            memmove(e, e + 1, (q->recycled_count + 1 - i) * sizeof *e);
            return tex;
        }
    }
    return 0;
}
GlFrame *gl_queue_target(GlQueue *q, uint64_t serial) { return find_target(q, serial, 0, 0); }
void gl_queue_release(GlQueue *q, uint64_t serial) {
    GlDepth **at = &q->depths;
    while (*at) {
        GlDepth *z = *at;
        if (z->serial != serial) {
            at = &z->next;
            continue;
        }
        *at = z->next;
        glDeleteTextures(1, &z->texture);
        glDeleteTextures(1, &z->snapshot);
        free(z);
    }
    for (size_t i = q->count; i > 0; i--) {
        GlFrame *t = q->targets + i - 1;
        if (t->serial != serial)
            continue;
        if (t->color && t->width > 0 && t->height > 0 && t->format != GL_RGBA16UI && t->format != GL_RGBA32UI) {
            rt_retire(q, t->width, t->height, t->format, t->color);
            t->color = 0;
        }
        gl_frame_fini(t);
        *t = q->targets[--q->count];
        gl_targets_ver++;
    }
}
void gl_queue_fini(GlQueue *q) {
    if (q->count)
        gl_targets_ver++;
    while (q->count)
        gl_frame_fini(&q->targets[--q->count]);
    while (q->depths)
        gl_queue_release(q, q->depths->serial);
    while (q->recycled_count)
        glDeleteTextures(1, &q->recycled[--q->recycled_count].texture);
    free(q->targets);
    *q = (GlQueue){0};
}
GLuint gl_depth_source(GlDepth *z) {
    if (!z || !z->texture)
        return 0;
    GLint draw = 0;
    if (gl_in_replay) {
        draw = (GLint)gl_bound_fbo;
        if (!draw || gl_bound_depth_tex != z->texture)
            return z->texture;
    } else {
        GLint attachment = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
        if (!draw)
            return z->texture;
        glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                              GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &attachment);
        if (attachment != GL_TEXTURE)
            return z->texture;
        glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                              GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &attachment);
        if ((GLuint)attachment != z->texture)
            return z->texture;
    }
    if (z->layers || (z->format != GL_DEPTH_COMPONENT32F && z->format != GL_DEPTH_COMPONENT16))
        return 0;
    if (gl_in_replay && gl_use_tex_barrier) {
        SDL_FunctionPointer barrier = tex_barrier_fn();
        if (barrier) {
            if (gl_need_tex_barrier) {
                barrier();
                gl_need_tex_barrier = 0;
            }
            return z->texture;
        }
    }
    // Sampling an attached depth texture is a feedback loop. Take an ordered
    // copy before drawing, keeping the attachment live for depth testing.
    GLint read, previous;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, draw);
    if (!z->snapshot) {
        glGenTextures(1, &z->snapshot);
        glBindTexture(GL_TEXTURE_2D, z->snapshot);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        glTexImage2D(GL_TEXTURE_2D, 0, z->format, z->width, z->height, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
    } else
        glBindTexture(GL_TEXTURE_2D, z->snapshot);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, z->width, z->height);
    glBindTexture(GL_TEXTURE_2D, previous);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
    return glGetError() == GL_NO_ERROR ? z->snapshot : 0;
}
static GLuint depth_buffer(GlQueue *q, GlFrame *f, const tex_t *tex, const view_t *view, int *stencil) {
    const nvn_texdesc *z = &tex->d;
    unsigned level = view && view->set_levels ? view->base_level : 0;
    unsigned layer = view && view->set_layers ? view->min_layer : 0;
    if (level >= 32 || level >= (z->levels ? z->levels : 1) || z->samples > 1)
        return 0;
    if (z->target == NVN_TEXTURE_TARGET_2D_ARRAY) {
        if (!view || !view->set_layers || view->nlayers != 1 || layer >= z->depth)
            return 0;
    } else if (z->target != NVN_TEXTURE_TARGET_2D || layer)
        return 0;
    if (view && view->set_format && view->format != z->format)
        return 0;
    unsigned w = z->width >> level, h = z->height >> level;
    if ((w ? w : 1) != f->width || (h ? h : 1) != f->height)
        return 0;
    GLenum fmt;
    *stencil = 0;
    switch (z->format) {
    case NVN_FORMAT_DEPTH16:
        fmt = GL_DEPTH_COMPONENT16;
        break;
    case NVN_FORMAT_DEPTH24:
        fmt = GL_DEPTH_COMPONENT24;
        break;
    case NVN_FORMAT_DEPTH32F:
        fmt = GL_DEPTH_COMPONENT32F;
        break;
    case NVN_FORMAT_DEPTH24_STENCIL8:
        fmt = GL_DEPTH24_STENCIL8;
        *stencil = 1;
        break;
    case NVN_FORMAT_DEPTH32F_STENCIL8:
        fmt = GL_DEPTH32F_STENCIL8;
        *stencil = 1;
        break;
    default:
        return 0;
    }
    GLuint object = 0;
    unsigned layers = z->target == NVN_TEXTURE_TARGET_2D_ARRAY ? z->depth : 0;
    if (q) {
        for (GlDepth *p = q->depths; p; p = p->next)
            if (p->serial == tex->serial && p->level == level)
                return p->layers == layers && p->width == f->width && p->height == f->height && p->format == fmt
                           ? p->texture
                           : 0;
        if (layers) {
            GLint limit;
            glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &limit);
            if (layers > (unsigned)limit)
                return 0;
        }
        glGenTextures(1, &object);
        GLint prev;
        GLenum target = layers ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D;
        glGetIntegerv(layers ? GL_TEXTURE_BINDING_2D_ARRAY : GL_TEXTURE_BINDING_2D, &prev);
        glBindTexture(target, object);
        glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, 0);
        GLenum type = fmt == GL_DEPTH32F_STENCIL8 ? GL_FLOAT_32_UNSIGNED_INT_24_8_REV
                      : *stencil                  ? GL_UNSIGNED_INT_24_8
                                                  : GL_FLOAT;
        GLenum ext = *stencil ? GL_DEPTH_STENCIL : GL_DEPTH_COMPONENT;
        if (layers)
            glTexImage3D(target, 0, fmt, f->width, f->height, layers, 0, ext, type, NULL);
        else
            glTexImage2D(target, 0, fmt, f->width, f->height, 0, ext, type, NULL);
        glBindTexture(target, prev);
    } else {
        if (layer || level)
            return 0;
        if (f->depth_serial && f->depth_serial == tex->serial)
            return f->depth;
        object = f->depth;
        glBindRenderbuffer(GL_RENDERBUFFER, object);
        glRenderbufferStorage(GL_RENDERBUFFER, fmt, f->width, f->height);
    }
    if (glGetError() != GL_NO_ERROR) {
        if (q)
            glDeleteTextures(1, &object);
        return 0;
    }
    if (q) {
        GlDepth *p = malloc(sizeof *p);
        if (!p) {
            glDeleteTextures(1, &object);
            return 0;
        }
        *p = (GlDepth){q->depths, tex->serial, 0, level, object, f->width, f->height, fmt, 0, layers};
        q->depths = p;
    } else
        f->depth_serial = tex->serial;
    return object;
}
static GlFrame *acquire_target(GlQueue *q, uint64_t serial, unsigned level, unsigned layer) {
    GlFrame *found = find_target(q, serial, level, layer);
    if (found)
        return found;
    if (q->count == q->capacity) {
        size_t cap = q->capacity ? 2 * q->capacity : 8;
        if (cap <= q->capacity || cap > SIZE_MAX / sizeof(GlFrame))
            return NULL;
        GlFrame *p = realloc(q->targets, cap * sizeof *p);
        if (!p)
            return NULL;
        q->targets = p;
        q->capacity = cap;
    }
    GlFrame *t = &q->targets[q->count++];
    *t = (GlFrame){.serial = serial, .level = level, .layer = layer};
    gl_targets_ver++;
    return t;
}
int gl_import_blocks(GLuint fb, GLenum target, unsigned level, GLenum format, int w, int h) {
    int small = format == GL_COMPRESSED_RED_RGTC1 || format == GL_COMPRESSED_SIGNED_RED_RGTC1 ||
                format == GL_COMPRESSED_RGBA_S3TC_DXT1_EXT || format == GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT ||
                format == GL_COMPRESSED_RGB_S3TC_DXT1_EXT || format == GL_COMPRESSED_SRGB_S3TC_DXT1_EXT;
    int large = format == GL_COMPRESSED_RGBA_S3TC_DXT5_EXT || format == GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT ||
                format == GL_COMPRESSED_RG_RGTC2 || format == GL_COMPRESSED_SIGNED_RG_RGTC2;
    if (!fb || w <= 0 || h <= 0 || level > 30 || (target != GL_TEXTURE_2D && target != GL_TEXTURE_2D_ARRAY) ||
        (!small && !large))
        return 0;
    unsigned bw = (w + 3u) / 4, bh = (h + 3u) / 4;
    uint64_t bytes = (uint64_t)bw * bh * (small ? 8 : 16);
    if (bytes > INT_MAX)
        return 0;
    GLint read, pack, unpack;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pack);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpack);
    GLuint tmp = 0;
    glGenBuffers(1, &tmp);
    if (!tmp)
        return 0;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fb);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, tmp);
    glBufferData(GL_PIXEL_PACK_BUFFER, bytes, NULL, GL_STREAM_COPY);
    glReadPixels(0, 0, bw, bh, GL_RGBA_INTEGER, small ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT, NULL);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, tmp);
    if (target == GL_TEXTURE_2D)
        glCompressedTexImage2D(target, level, format, w, h, 0, bytes, NULL);
    else
        glCompressedTexImage3D(target, level, format, w, h, 1, 0, bytes, NULL);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, unpack);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, pack);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
    glDeleteBuffers(1, &tmp);
    return glGetError() == GL_NO_ERROR;
}
static GLenum color_format(unsigned requested) {
    GLenum format;
    switch (requested) {
    case NVN_FORMAT_R8:
        format = GL_R8;
        break;
    case NVN_FORMAT_RG8:
        format = GL_RG8;
        break;
    case NVN_FORMAT_R16:
        format = GL_R16;
        break;
    case NVN_FORMAT_RG16:
        format = GL_RG16;
        break;
    case NVN_FORMAT_R16F:
        format = GL_R16F;
        break;
    case NVN_FORMAT_RG16F:
        format = GL_RG16F;
        break;
    case NVN_FORMAT_R32F:
        format = GL_R32F;
        break;
    case NVN_FORMAT_RG32F:
        format = GL_RG32F;
        break;
    case NVN_FORMAT_RGBA32F:
        format = GL_RGBA32F;
        break;
    case NVN_FORMAT_RGBA8:
        format = GL_RGBA8;
        break;
    case NVN_FORMAT_RGBA8SN:
        format = GL_RGBA8_SNORM;
        break;
    case NVN_FORMAT_RGBA8_SRGB:
        format = GL_SRGB8_ALPHA8;
        break;
    case NVN_FORMAT_RGB10A2:
        format = GL_RGB10_A2;
        break;
    case NVN_FORMAT_RGBA16F:
        format = GL_RGBA16F;
        break;
    case NVN_FORMAT_R11G11B10F:
        format = GL_R11F_G11F_B10F;
        break;
    default:
        return 0;
    }
    return format;
}
static int region_ok(const NVNcopyRegion *r, int w, int h) {
    return r->depth == 1 && r->zoffset == 0 && r->width > 0 && r->height > 0 && r->xoffset >= 0 && r->yoffset >= 0 &&
           r->xoffset <= w - r->width && r->yoffset <= h - r->height;
}
static int copy_color(GlQueue *q, const p_copy_t2t *a) {
    if (!q || !a->src || !a->dst || a->src->serial == a->dst->serial || a->src->d.target != NVN_TEXTURE_TARGET_2D ||
        a->dst->d.target != NVN_TEXTURE_TARGET_2D || a->src->d.samples > 1 || a->dst->d.samples > 1 || (a->flags & ~15))
        return 0;
    unsigned sl = a->has_sv && a->sv.set_levels ? a->sv.base_level : 0;
    unsigned dl = a->has_dv && a->dv.set_levels ? a->dv.base_level : 0;
    if (sl >= 32 || dl >= 32 || dl >= (a->dst->d.levels ? a->dst->d.levels : 1))
        return 0;
    GlFrame *src = find_target(q, a->src->serial, sl, 0);
    unsigned w = a->dst->d.width >> dl, h = a->dst->d.height >> dl;
    if (!w)
        w = 1;
    if (!h)
        h = 1;
    if (!src || !src->fb || w > INT_MAX || h > INT_MAX || !region_ok(&a->sr, src->width, src->height) ||
        !region_ok(&a->dr, w, h))
        return 0;
    GLenum format = color_format(a->has_dv && a->dv.set_format ? a->dv.format : a->dst->d.format);
    if (!format)
        return 0;
    GlFrame *dst = acquire_target(q, a->dst->serial, dl, 0);
    if (!dst)
        return 0;
    src = find_target(q, a->src->serial, sl, 0);
    GLint read, draw, tex;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex);
    GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST), srgb = glIsEnabled(GL_FRAMEBUFFER_SRGB);
    if (!dst->fb) {
        glGenFramebuffers(1, &dst->fb);
        glGenTextures(1, &dst->color);
        glBindTexture(GL_TEXTURE_2D, dst->color);
        glTexImage2D(GL_TEXTURE_2D, 0, format, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glBindTexture(GL_TEXTURE_2D, tex);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst->fb);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dst->color, 0);
        dst->width = w;
        dst->height = h;
        dst->format = format;
    } else if (dst->width != w || dst->height != h)
        return 0;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, src->fb);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst->fb);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_FRAMEBUFFER_SRGB);
    int x = a->sr.xoffset, y = a->sr.yoffset, u = a->dr.xoffset, v = a->dr.yoffset;
    int flipx = a->flags & NVN_COPY_FLAGS_MIRROR_X_BIT, flipy = a->flags & NVN_COPY_FLAGS_MIRROR_Y_BIT;
    glBlitFramebuffer(x + (flipx ? a->sr.width : 0), y + (flipy ? a->sr.height : 0), x + (flipx ? 0 : a->sr.width),
                      y + (flipy ? 0 : a->sr.height), u, v, u + a->dr.width, v + a->dr.height, GL_COLOR_BUFFER_BIT,
                      (a->flags & NVN_COPY_FLAGS_LINEAR_FILTER_BIT) ? GL_LINEAR : GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, draw);
    toggle(GL_SCISSOR_TEST, scissor);
    toggle(GL_FRAMEBUFFER_SRGB, srgb);
    dst->revision++;
    dst->valid = glGetError() == GL_NO_ERROR;
    return dst->valid;
}
static void invalidate_uniforms(GlBindings *s, uint64_t dst, uint64_t bytes) {
    for (int st = 0; st < GL_GUEST_STAGES; st++)
        for (int slot = 0; slot < 32; slot++) {
            if (!s->buffers[st][slot])
                continue;
            const p_bind_buf *u = &s->uniform[st][slot];
            if (u->size && u->addr < dst + bytes && dst < u->addr + u->size) {
                s->stale[st] |= 1u << slot;
                s->dirty = 1;
            }
        }
}
typedef struct {
    GLenum func;
    GLuint compare, write, ref;
} GlStencil;
static void stencil_apply(unsigned i, const GlStencil *s) {
    GLenum face = i ? GL_BACK : GL_FRONT;
    glStencilFuncSeparate(face, s->func, s->ref, s->compare);
    glStencilMaskSeparate(face, s->write);
}
static int stencil_ops(unsigned i, GlStencil *s, unsigned fn, unsigned fail, unsigned zfail, unsigned pass) {
    static const GLenum ops[] = {0,       GL_KEEP,   GL_ZERO,      GL_REPLACE,  GL_INCR,
                                 GL_DECR, GL_INVERT, GL_INCR_WRAP, GL_DECR_WRAP};
    if (!fn || fn > 8 || !fail || fail > 8 || !zfail || zfail > 8 || !pass || pass > 8)
        return 0;
    s->func = GL_NEVER + fn - 1;
    stencil_apply(i, s);
    glStencilOpSeparate(i ? GL_BACK : GL_FRONT, ops[fail], ops[zfail], ops[pass]);
    return 1;
}
static void finish_samples(GlQueue *queue, GLuint query) {
    GLuint64 count = 0;
    glEndQuery(GL_SAMPLES_PASSED);
    glGetQueryObjectui64v(query, GL_QUERY_RESULT, &count);
    queue->samples += count;
}

static int replay(GlQueue *queue, GlFrame *frame, const op_hdr *first, size_t bytes, const GlResources *resources,
                  const GlPool *storage) {
    if (frame)
        frame->valid = 0;
    if (!first || !resources || !storage || !storage->buffer || !storage->guest)
        return 0;
    gl_in_replay = 1;
    gl_bound_fbo = 0;
    gl_bound_depth_tex = 0;
    const GlProgram *program = NULL;
    const prog_t *bound = NULL;
    const prog_t *cs_bound = NULL;
    uint64_t cs_serial = 0;
    uint64_t bound_serial = 0;
    GlBindings bindings = {0};
    bindings.verify_bindings = env_flag("GL_VERIFY_BINDINGS");
    bindings.direct_ubo = env_flag("GL_DIRECT_UBO");
    gl_use_tex_barrier = env_flag("GL_TEX_BARRIER");
    int verify_ops = env_flag("GL_VERIFY_OPS");
    static struct {
        SDL_GLContext ctx;
        GLint max_units, max_ubos, max_storage, alignment, uniform_alignment;
        void (*bind_tex_unit)(GLuint, GLuint);
    } limits;
    SDL_GLContext ctx = SDL_GL_GetCurrentContext();
    if (!ctx || limits.ctx != ctx) {
        GLint major = 0, minor = 0;
        limits.ctx = ctx;
        limits.max_units = limits.max_ubos = limits.max_storage = limits.alignment = limits.uniform_alignment = 0;
        limits.bind_tex_unit = NULL;
        glGetIntegerv(GL_MAJOR_VERSION, &major);
        glGetIntegerv(GL_MINOR_VERSION, &minor);
        glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &limits.max_units);
        glGetIntegerv(GL_MAX_UNIFORM_BUFFER_BINDINGS, &limits.max_ubos);
        glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &limits.uniform_alignment);
        if (SDL_GL_ExtensionSupported("GL_ARB_shader_storage_buffer_object")) {
            glGetIntegerv(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS, &limits.max_storage);
            glGetIntegerv(GL_SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT, &limits.alignment);
        }
        if ((major > 4 || (major == 4 && minor >= 5)) || SDL_GL_ExtensionSupported("GL_ARB_direct_state_access"))
            limits.bind_tex_unit = (void (*)(GLuint, GLuint))SDL_GL_GetProcAddress("glBindTextureUnit");
    }
    bindings.bind_tex_unit = limits.bind_tex_unit;
    bindings.max_units = limits.max_units;
    bindings.max_ubos = limits.max_ubos;
    bindings.max_storage = limits.max_storage;
    bindings.alignment = limits.alignment;
    bindings.uniform_alignment = limits.uniform_alignment;
    const pool_t *pool = storage->guest;
    GlMemory mem = {storage, queue};
    int ok = 0, width = 0, height = 0;
    GLuint vao, b[3], tex[6], multi = 0, depth_fb = 0;
    GlFrame depth_only = {0};
    int colors = 0, primary = -1, declared = 0;
    size_t attachments[8] = {0};
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    int depth_write = 1, has_depth = 0, has_stencil = 0;
    GlStencil stencil[2] = {{GL_ALWAYS, 255, 255, 0}, {GL_ALWAYS, 255, 255, 0}};
    glDisable(GL_STENCIL_TEST);
    for (unsigned i = 0; i < 2; i++)
        stencil_apply(i, stencil + i);
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenBuffers(1, b);
    b[1] = storage->buffer;
    glGenBuffers(1, b + 2);
    glBindBuffer(GL_COPY_READ_BUFFER, b[1]);
    NVNbufferRange ranges[16] = {0};
    vs_st streams[16] = {0};
    glGenTextures(5, tex + 1);
    float zero[16384] = {0};
    glBindBuffer(GL_UNIFORM_BUFFER, b[0]);
    glBufferData(GL_UNIFORM_BUFFER, sizeof zero, zero, GL_STATIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, b[0]);
    glActiveTexture(GL_TEXTURE1);
    glBindSampler(1, 0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, tex[1]);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, zero);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, tex[2]);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, zero);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY, tex[3]);
    glTexImage3D(GL_TEXTURE_CUBE_MAP_ARRAY, 0, GL_RGBA8, 1, 1, 6, 0, GL_RGBA, GL_UNSIGNED_BYTE, zero);
    glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_CUBE_MAP, tex[4]);
    for (int face = 0; face < 6; face++)
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, zero);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_3D, tex[5]);
    glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA8, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, zero);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_DITHER);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_RASTERIZER_DISCARD);
    unsigned mask = ~0u;
    glDisable(GL_DEPTH_CLAMP);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_COLOR_LOGIC_OP);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_POLYGON_OFFSET_LINE);
    glDisable(GL_POLYGON_OFFSET_POINT);
    glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glFrontFace(GL_CCW);
    glBlendFunc(GL_ONE, GL_ZERO);
    glBlendEquation(GL_FUNC_ADD);
    write_channels(mask);
    // Full-screen passes may put their vertices exactly on the negative near plane.
    glClipControl(GL_UPPER_LEFT, queue && queue->depth_minus_w ? GL_NEGATIVE_ONE_TO_ONE : GL_ZERO_TO_ONE);
    p_bind_vattr attrs = {0};
    int draws = 0, enabled = 0, render = 1;
    size_t record = 0;
    unsigned opcode = OP_COUNT_;
    const op_hdr *current = NULL;
    GLuint query = 0;
    if (queue && queue->count_samples) {
        glGenQueries(1, &query);
        glBeginQuery(GL_SAMPLES_PASSED, query);
    }
    if (bytes < sizeof *first || first->op != OP_BEGIN)
        goto done;
    for (const op_hdr *h = first; bytes >= sizeof *h; h = nvn_op_next(h)) {
        record++;
        opcode = h->op;
        if (h->size < sizeof *h || h->size > bytes || h->size % 8)
            goto done;
        current = h;
        bytes -= h->size;
#define ARG(type)                                                                                                      \
    if (h->size < sizeof *h + sizeof(type))                                                                            \
        goto done;                                                                                                     \
    const type *a = nvn_op_payload(h)
// nvn_api_cmd.c records only n elements for these binds (RECN).
#define ARRAY_ARG(type, field)                                                                                         \
    if (h->size < sizeof *h + offsetof(type, field))                                                                   \
        goto done;                                                                                                     \
    const type *a = nvn_op_payload(h);                                                                                 \
    if ((unsigned)a->first > 16 || (unsigned)a->n > 16u - a->first ||                                                  \
        h->size < sizeof *h + offsetof(type, field) + (size_t)a->n * sizeof a->field[0])                               \
    goto done
        switch (h->op) {
        case OP_BEGIN:
            if (h != first)
                goto done;
            break;
        case OP_SET_TEX_POOL:
        case OP_SET_SAMP_POOL: {
            ARG(p_set_pool);
            if (!queue || !a->pool)
                goto done;
            if (h->op == OP_SET_TEX_POOL)
                queue->textures = *a->pool;
            else
                queue->samplers = *a->pool;
            break;
        }
        case OP_RESET_COUNTER: {
            ARG(p_reset_counter);
            if (!queue || a->type != NVN_COUNTER_TYPE_SAMPLES_PASSED)
                goto done;
            if (query)
                glEndQuery(GL_SAMPLES_PASSED);
            else
                glGenQueries(1, &query);
            queue->count_samples = 1;
            queue->samples = 0;
            glBeginQuery(GL_SAMPLES_PASSED, query);
            break;
        }
        case OP_REPORT_COUNTER: {
            ARG(p_report_counter);
            int samples = a->type == NVN_COUNTER_TYPE_SAMPLES_PASSED;
            if (samples && !query)
                goto done;
            if (!samples && a->type != NVN_COUNTER_TYPE_TIMESTAMP && a->type != NVN_COUNTER_TYPE_TIMESTAMP_TOP)
                goto done;
            GLintptr dst = bind_range(mem, GL_COPY_WRITE_BUFFER, a->addr, 16);
            if (dst < 0)
                goto done;
            if (a->type == NVN_COUNTER_TYPE_TIMESTAMP)
                glFinish();
            if (samples) {
                finish_samples(queue, query);
                glBeginQuery(GL_SAMPLES_PASSED, query);
            }
            uint64_t record[2] = {samples ? queue->samples : 0, (uint64_t)((unsigned __int128)kern_now_ns() * 12 / 625)};
            memcpy((void *)(uintptr_t)a->addr, record, 16);
            glBufferSubData(GL_COPY_WRITE_BUFFER, dst, 16, record);
            invalidate_uniforms(&bindings, a->addr, 16);
            break;
        }
        case OP_UPDATE_UB: {
            ARG(p_update_ub);
            if (a->size > h->size - sizeof *h - sizeof *a)
                goto done;
            GLintptr dst = bind_range(mem, GL_COPY_WRITE_BUFFER, a->dst, a->size);
            if (dst < 0)
                goto done;
            glBufferSubData(GL_COPY_WRITE_BUFFER, dst, a->size, a->data);
            invalidate_uniforms(&bindings, a->dst, a->size);
            break;
        }
        case OP_SET_RT: {
            ARG(p_set_rt);
            bindings.dirty = 1;
            if (a->n < 0 || a->n > 8 || (!a->n && !a->depth) || (!queue && a->n != 1))
                goto done;
            if (queue)
                for (int j = 0; j < colors; j++)
                    if (attachments[j] != SIZE_MAX)
                        queue->targets[attachments[j]].valid = 1;
            colors = 0;
            declared = a->n;
            primary = -1;
            // Preserve fragment output locations across holes in the target list.
            for (int j = 0; j < 8; j++)
                attachments[j] = SIZE_MAX;
            for (int slot = 0; slot < a->n; slot++) {
                const tex_t *color = a->color[slot];
                if (!color) {
                    if (!queue)
                        goto done;
                    continue;
                }
                const nvn_texdesc *d = &color->d;
                const view_t *v = a->has_cview[slot] ? a->cview + slot : NULL;
                unsigned level = v && v->set_levels ? v->base_level : 0;
                unsigned layer = v && v->set_layers ? v->min_layer : 0;
                if (level >= 32 || level >= (d->levels ? d->levels : 1))
                    goto done;
                if (d->target != NVN_TEXTURE_TARGET_2D && d->target != NVN_TEXTURE_TARGET_2D_ARRAY &&
                    d->target != NVN_TEXTURE_TARGET_3D && d->target != NVN_TEXTURE_TARGET_CUBEMAP &&
                    d->target != NVN_TEXTURE_TARGET_CUBEMAP_ARRAY)
                    goto done;
                unsigned layers = d->target == NVN_TEXTURE_TARGET_2D ? 1 : d->depth;
                if (d->target == NVN_TEXTURE_TARGET_CUBEMAP)
                    layers = 6;
                if (d->target == NVN_TEXTURE_TARGET_CUBEMAP_ARRAY && layers % 6)
                    goto done;
                if (d->target == NVN_TEXTURE_TARGET_3D)
                    layers = layers >> level ? layers >> level : 1;
                if (layer >= layers || (layers > 1 && (!v || !v->set_layers || v->nlayers != 1)))
                    goto done;
                unsigned requested = v && v->set_format ? v->format : d->format;
                int small = requested == NVN_FORMAT_RGBA16UI && d->target == NVN_TEXTURE_TARGET_2D &&
                            (d->format == NVN_FORMAT_RGTC1_UNORM || d->format == NVN_FORMAT_RGTC1_SNORM ||
                             d->format == NVN_FORMAT_RGBA_DXT1 || d->format == NVN_FORMAT_RGBA_DXT1_SRGB ||
                             d->format == NVN_FORMAT_RGB_DXT1 || d->format == NVN_FORMAT_RGB_DXT1_SRGB);
                int blocks = small || (requested == NVN_FORMAT_RGBA32UI && d->target == NVN_TEXTURE_TARGET_2D &&
                                       (d->format == NVN_FORMAT_RGBA_DXT5 || d->format == NVN_FORMAT_RGBA_DXT5_SRGB ||
                                        d->format == NVN_FORMAT_RGTC2_UNORM || d->format == NVN_FORMAT_RGTC2_SNORM));
                if (!blocks && requested != d->format &&
                    !((requested == NVN_FORMAT_RGBA8 || requested == NVN_FORMAT_RGBA8_SRGB) &&
                      (d->format == NVN_FORMAT_RGBA8 || d->format == NVN_FORMAT_RGBA8_SRGB)))
                    goto done;
                GLenum format = small ? GL_RGBA16UI : blocks ? GL_RGBA32UI : color_format(requested);
                if (!format)
                    goto done;
                if (!d->width || !d->height || d->width > INT_MAX || d->height > INT_MAX || d->samples > 1)
                    goto done;
                if (queue) {
                    frame = acquire_target(queue, color->serial, level, layer);
                    if (!frame)
                        goto done;
                    attachments[slot] = frame - queue->targets;
                    for (int j = 0; j < slot; j++)
                        if (attachments[j] == attachments[slot])
                            goto done;
                    frame->revision++;
                    frame->valid = 0;
                } else if (level || layer || (width && frame->serial != color->serial))
                    goto done;
                if (!frame->fb) {
                    glGenFramebuffers(1, &frame->fb);
                    glGenTextures(1, &frame->color);
                    if (!queue)
                        glGenRenderbuffers(1, &frame->depth);
                }
                tex[0] = frame->color;
                glBindFramebuffer(GL_FRAMEBUFFER, frame->fb);
                width = d->width >> level;
                height = d->height >> level;
                if (blocks) {
                    width = (width + 3u) / 4;
                    height = (height + 3u) / 4;
                }
                if (!width)
                    width = 1;
                if (!height)
                    height = 1;
                if (primary < 0)
                    primary = slot;
                else if (queue->targets[attachments[primary]].width != width ||
                         queue->targets[attachments[primary]].height != height)
                    goto done;
                if (width != frame->width || height != frame->height || frame->serial != color->serial ||
                    frame->format != format) {
                    bindings.dirty = 1;
                    GLuint previous = 0, pooled = 0;
                    if (width == frame->width && height == frame->height && frame->serial == color->serial &&
                        frame->format != format) {
                        // Copy the stored bytes unchanged when switching transfer functions.
                        previous = frame->color;
                        glGenTextures(1, &tex[0]);
                    } else if (queue && !blocks && (pooled = rt_pool_take(queue, width, height, format))) {
                        if (frame->color)
                            rt_retire(queue, frame->width, frame->height, frame->format, frame->color);
                        frame->color = pooled;
                        tex[0] = pooled;
                    }
                    if (!pooled) {
                        if (queue && !previous && (!frame->color || (frame->width > 0 && frame->height > 0 && !blocks))) {
                            if (frame->color)
                                rt_retire(queue, frame->width, frame->height, frame->format, frame->color);
                            glGenTextures(1, &frame->color);
                            tex[0] = frame->color;
                        }
                        bindings.tex_cache[0] = 0;
                        glBindTexture(GL_TEXTURE_2D, tex[0]);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
                        glTexImage2D(GL_TEXTURE_2D, 0, format, width, height, 0, blocks ? GL_RGBA_INTEGER : GL_RGBA,
                                     small    ? GL_UNSIGNED_SHORT
                                     : blocks ? GL_UNSIGNED_INT
                                              : GL_UNSIGNED_BYTE,
                                     NULL);
                        if (previous) {
                            glDisable(GL_FRAMEBUFFER_SRGB);
                            glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, width, height);
                        }
                        if (verify_ops && glGetError() != GL_NO_ERROR) {
                            if (previous)
                                glDeleteTextures(1, tex);
                            goto done;
                        }
                        if (previous) {
                            glDeleteTextures(1, &previous);
                            frame->color = tex[0];
                        }
                    }
                    if (frame->serial != color->serial)
                        gl_targets_ver++;
                    frame->width = width;
                    frame->height = height;
                    frame->serial = color->serial;
                    frame->format = format;
                    frame->depth_serial = 0;
                }
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[0], 0);
                colors = slot + 1;
            }
            gl_bound_depth_tex = 0;
            if (!colors) {
                if (!a->depth)
                    goto done;
                unsigned l = a->has_dview && a->dview.set_levels ? a->dview.base_level : 0;
                const nvn_texdesc *z = &a->depth->d;
                if (l >= 32 || !z->width || !z->height || z->width > INT_MAX || z->height > INT_MAX)
                    goto done;
                width = z->width >> l;
                height = z->height >> l;
                if (!width)
                    width = 1;
                if (!height)
                    height = 1;
                if (!depth_fb)
                    glGenFramebuffers(1, &depth_fb);
                if (!depth_fb)
                    goto done;
                glBindFramebuffer(GL_FRAMEBUFFER, depth_fb);
                glDrawBuffer(GL_NONE);
                glReadBuffer(GL_NONE);
                depth_only = (GlFrame){.fb = depth_fb, .width = width, .height = height};
                frame = &depth_only;
            } else if (colors > 1) {
                if (!multi)
                    glGenFramebuffers(1, &multi);
                glBindFramebuffer(GL_FRAMEBUFFER, multi);
                GLenum draw_buffers[8];
                for (int i = 0; i < 8; i++) {
                    GLuint image = attachments[i] != SIZE_MAX ? queue->targets[attachments[i]].color : 0;
                    draw_buffers[i] = image ? GL_COLOR_ATTACHMENT0 + i : GL_NONE;
                    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, GL_TEXTURE_2D, image, 0);
                }
                glDrawBuffers(colors, draw_buffers);
                glReadBuffer(GL_COLOR_ATTACHMENT0 + primary);
                frame = queue->targets + attachments[primary];
            }
            gl_bound_fbo = !colors ? depth_fb : colors > 1 ? multi : frame->fb;
            write_targets(mask, colors);
            glEnable(GL_FRAMEBUFFER_SRGB);
            has_depth = a->depth != NULL;
            has_stencil = 0;
            GLuint zbuf = 0;
            if (has_depth) {
                zbuf = depth_buffer(queue, frame, a->depth, a->has_dview ? &a->dview : NULL, &has_stencil);
                if (!zbuf)
                    goto done;
            }
            if (queue && has_depth && a->depth->d.target == NVN_TEXTURE_TARGET_2D_ARRAY) {
                unsigned layer = a->dview.min_layer;
                glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, zbuf, 0, layer);
                glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, has_stencil ? zbuf : 0, 0, layer);
            } else if (queue) {
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, zbuf, 0);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_TEXTURE_2D, has_stencil ? zbuf : 0, 0);
            } else {
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, zbuf);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER,
                                          has_stencil ? zbuf : 0);
            }
            gl_bound_depth_tex = queue ? zbuf : 0;
            if ((verify_ops || (!queue && !draws)) &&
                glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
                goto done;
            break;
        }
        case OP_CLEAR_COLOR: {
            ARG(p_clear_color);
            if (!frame || (unsigned)a->index >= (unsigned)declared)
                goto done;
            // A disabled pass or a declared slot without an image has no destination.
            if (!render || !(a->mask & 15) || (queue && attachments[a->index] == SIZE_MAX))
                break;
            write_channels(a->mask);
            GLenum fmt = queue ? queue->targets[attachments[a->index]].format : frame->format;
            if (fmt == GL_RGBA32UI || fmt == GL_RGBA16UI) {
                GLuint bits[4];
                memcpy(bits, a->rgba, sizeof bits);
                glClearBufferuiv(GL_COLOR, a->index, bits);
            } else
                glClearBufferfv(GL_COLOR, a->index, a->rgba);
            write_targets(mask, colors);
            break;
        }
        case OP_CLEAR_DS: {
            ARG(p_clear_ds);
            if (!render)
                break;
            bindings.dirty = 1;
            if (!has_depth)
                goto done;
            if (has_stencil && a->stencil_mask) {
                glStencilMask(a->stencil_mask);
                glClearBufferiv(GL_STENCIL, 0, &a->stencil);
                for (unsigned i = 0; i < 2; i++)
                    stencil_apply(i, stencil + i);
            }
            if (a->depth_mask) {
                glDepthMask(GL_TRUE);
                glClearBufferfv(GL_DEPTH, 0, &a->depth);
                glDepthMask(depth_write);
                gl_need_tex_barrier = 1;
            }
            break;
        }
        case OP_SCISSOR: {
            ARG(p_scissor);
            glEnable(GL_SCISSOR_TEST);
            glScissor(a->x, a->y, a->w > 0 ? a->w : 0, a->h > 0 ? a->h : 0);
            break;
        }
        case OP_BIND_STATE: {
            ARG(p_bind_state);
            if (a->kind == 0) {
                blend_st s;
                memcpy(&s, a->bytes, sizeof s);
                if (!bind_blend(&s))
                    goto done;
                break;
            }
            if (a->kind == 1) {
                color_st s;
                memcpy(&s, a->bytes, sizeof s);
                if (s.alpha_func != NVN_ALPHA_FUNC_ALWAYS)
                    goto done;
                for (int i = 0; i < 8; i++) {
                    if (s.blend_en & (1u << i))
                        glEnablei(GL_BLEND, i);
                    else
                        glDisablei(GL_BLEND, i);
                }
                toggle(GL_COLOR_LOGIC_OP, s.logic_op != NVN_LOGIC_OP_COPY);
                glLogicOp(GL_CLEAR + s.logic_op);
                break;
            }
            if (a->kind == 3) {
                ms_st s;
                memcpy(&s, a->bytes, sizeof s);
                if (s.samples > 1 || s.raster_samples > 1 || s.cov2color_en || s.sl_en)
                    goto done;
                toggle(GL_MULTISAMPLE, s.enable);
                toggle(GL_SAMPLE_ALPHA_TO_COVERAGE, s.a2c);
                break;
            }
            if (a->kind == 4) {
                poly_st s;
                memcpy(&s, a->bytes, sizeof s);
                if (s.mode > NVN_POLYGON_MODE_FILL)
                    goto done;
                toggle(GL_CULL_FACE, s.cull);
                if (s.cull)
                    glCullFace(s.cull == NVN_FACE_FRONT  ? GL_FRONT
                               : s.cull == NVN_FACE_BACK ? GL_BACK
                                                         : GL_FRONT_AND_BACK);
                glFrontFace(s.front == NVN_FRONT_FACE_CCW ? GL_CCW : GL_CW);
                glPolygonMode(GL_FRONT_AND_BACK, GL_POINT + s.mode);
                toggle(GL_POLYGON_OFFSET_FILL, s.offset_en & NVN_POLYGON_OFFSET_ENABLE_FILL);
                toggle(GL_POLYGON_OFFSET_LINE, s.offset_en & NVN_POLYGON_OFFSET_ENABLE_LINE);
                toggle(GL_POLYGON_OFFSET_POINT, s.offset_en & NVN_POLYGON_OFFSET_ENABLE_POINT);
                break;
            }
            if (a->kind == 6) {
                float size;
                memcpy(&size, a->bytes, sizeof size);
                if (!(size > 0))
                    goto done;
                glPointSize(size);
                break;
            }
            if (a->kind == 5) {
                ds_st ds;
                memcpy(&ds, a->bytes, sizeof ds);
                if (ds.df < NVN_DEPTH_FUNC_NEVER || ds.df > NVN_DEPTH_FUNC_ALWAYS)
                    goto done;
                if (ds.st && (!stencil_ops(0, stencil, ds.sf_f, ds.fail_f, ds.zfail_f, ds.zpass_f) ||
                              !stencil_ops(1, stencil + 1, ds.sf_b, ds.fail_b, ds.zfail_b, ds.zpass_b)))
                    goto done;
                toggle(GL_STENCIL_TEST, ds.st);
                if (ds.dt)
                    glEnable(GL_DEPTH_TEST);
                else
                    glDisable(GL_DEPTH_TEST);
                glDepthFunc(GL_NEVER + ds.df - NVN_DEPTH_FUNC_NEVER);
                depth_write = ds.dw;
                glDepthMask(depth_write);
                break;
            }
            if (a->kind != 2)
                goto done;
            chmask_st state;
            memcpy(&state, a->bytes, sizeof state);
            mask = state.mask;
            write_targets(mask, colors);
            break;
        }
        case OP_STENCIL: {
            ARG(p_stencil);
            if ((unsigned)a->face > 3 || (unsigned)a->which > 2)
                goto done;
            for (unsigned i = 0; i < 2; i++)
                if (a->face & (1u << i)) {
                    if (!a->which)
                        stencil[i].compare = a->value_mask & 255;
                    else if (a->which == 1)
                        stencil[i].write = a->mask & 255;
                    else
                        stencil[i].ref = a->ref & 255;
                    stencil_apply(i, stencil + i);
                }
            break;
        }
        case OP_RASTER_DISCARD: {
            ARG(p_flag);
            if (a->value)
                glEnable(GL_RASTERIZER_DISCARD);
            else
                glDisable(GL_RASTERIZER_DISCARD);
            break;
        }
        case OP_DEPTH_RANGE: {
            ARG(p_depth_range);
            glDepthRange(a->n, a->f);
            break;
        }
        case OP_VIEWPORTS: {
            ARG(p_viewports);
            if (a->first || a->n != 1)
                goto done;
            glViewportArrayv(0, 1, a->v[0]);
            glDepthRange(a->v[0][4], a->v[0][5]);
            break;
        }
        case OP_BIND_PROGRAM: {
            ARG(p_bind_program);
            if ((unsigned)a->stages > 63)
                goto done;
            if (a->stages & NVN_SHADER_STAGE_COMPUTE_BIT) {
                cs_bound = a->prog;
                cs_serial = cs_bound ? cs_bound->serial : 0;
            }
            if (!(a->stages & 3))
                break;
            if ((a->stages & 3) != 3)
                goto done;
            bound = a->prog;
            bound_serial = bound ? bound->serial : 0;
            program = NULL;
            bindings.dirty = 1;
            break;
        }
        case OP_BIND_VATTR: {
            ARRAY_ARG(p_bind_vattr, st);
            if (a->first)
                goto done;
            attrs.n = a->n;
            memcpy(attrs.st, a->st, a->n * sizeof a->st[0]);
            break;
        }
        case OP_BIND_VSTREAM: {
            ARRAY_ARG(p_bind_vstream, st);
            if (a->first)
                goto done;
            memset(streams, 0, sizeof streams);
            memcpy(streams, a->st, a->n * sizeof a->st[0]);
            break;
        }
        case OP_BIND_VBUF: {
            ARRAY_ARG(p_bind_vbuf, r);
            memcpy(ranges + a->first, a->r, a->n * sizeof a->r[0]);
            glBindBuffer(GL_ARRAY_BUFFER, b[1]);
            break;
        }
        case OP_BIND_TEX: {
            if (h->size < sizeof *h + offsetof(p_bind_handles, h))
                goto done;
            const p_bind_handles *a = nvn_op_payload(h);
            if ((unsigned)a->stage >= GL_GUEST_STAGES || (unsigned)a->n > 32 || (unsigned)a->first > 128u - a->n ||
                h->size < sizeof *h + offsetof(p_bind_handles, h) + a->n * sizeof a->h[0])
                goto done;
            memcpy(bindings.handles[a->stage] + a->first, a->h, a->n * sizeof a->h[0]);
            bindings.dirty = 1;
            break;
        }
        case OP_BIND_SSBO: {
            ARG(p_bind_buf);
            if ((unsigned)a->stage >= GL_GUEST_STAGES || (unsigned)a->index >= 16)
                goto done;
            bindings.storage[a->stage][a->index] = *a;
            bindings.dirty = 1;
            break;
        }
        case OP_BIND_UBO: {
            ARG(p_bind_buf);
            if ((unsigned)a->stage >= GL_GUEST_STAGES || (unsigned)a->index >= 32)
                goto done;
            bindings.uniform[a->stage][a->index] = *a;
            bindings.stale[a->stage] |= 1u << a->index;
            bindings.dirty = 1;
            break;
        }
        case OP_COPY_T2T: {
            ARG(p_copy_t2t);
            int copied = copy_color(queue, a);
            if (queue && colors)
                frame = queue->targets + attachments[primary];
            if (!copied) {
                if (a->src && a->dst)
                    fprintf(stderr, "copy formats %d to %d targets %d to %d flags %d\n", a->src->d.format,
                            a->dst->d.format, a->src->d.target, a->dst->d.target, a->flags);
                goto done;
            }
            bindings.dirty = 1;
            break;
        }
        case OP_COPY_B2B: {
            ARG(p_copy_b2b);
            GLintptr src = bind_range(mem, GL_COPY_READ_BUFFER, a->src, a->size);
            GLintptr dst = bind_range(mem, GL_COPY_WRITE_BUFFER, a->dst, a->size);
            if (src < 0 || dst < 0)
                goto done;
            glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, src, dst, a->size);
            invalidate_uniforms(&bindings, a->dst, a->size);
            break;
        }
        case OP_RENDER_ENABLE: {
            ARG(p_flag);
            render = a->value != 0;
            break;
        }
        case OP_RENDER_COND: {
            ARG(p_render_cond);
            GLintptr src = bind_range(mem, GL_COPY_READ_BUFFER, a->addr, 32);
            if (src < 0 || (unsigned)a->mode > 1)
                goto done;
            uint64_t records[4];
            glGetBufferSubData(GL_COPY_READ_BUFFER, src, 32, records);
            render = (records[0] == records[2]) != a->mode;
            break;
        }
        case OP_DEPTH_CLAMP: {
            ARG(p_flag);
            if (a->value)
                glEnable(GL_DEPTH_CLAMP);
            else
                glDisable(GL_DEPTH_CLAMP);
            break;
        }
        case OP_BLEND_COLOR: {
            ARG(p_blend_color);
            glBlendColor(a->rgba[0], a->rgba[1], a->rgba[2], a->rgba[3]);
            break;
        }
        case OP_POLY_OFFSET: {
            ARG(p_poly_offset);
            if (a->clamp != 0)
                goto done;
            glPolygonOffset(a->factor, a->units);
            break;
        }
        case OP_BARRIER:
            if (SDL_GL_ExtensionSupported("GL_ARB_shader_image_load_store"))
                glMemoryBarrier(GL_ALL_BARRIER_BITS);
            else
                glFinish();
            break;
        case OP_DISPATCH: {
            ARG(p_dispatch);
            if (a->x < 0 || a->y < 0 || a->z < 0)
                goto done;
            if (!a->x || !a->y || !a->z)
                break;
            if (!cs_bound || !cs_serial || cs_bound->serial != cs_serial)
                goto done;
            const GlProgram *cs = NULL;
            for (size_t i = 0; i < resources->nprograms; i++)
                if (resources->programs[i].guest == cs_bound && resources->programs[i].serial == cs_serial)
                    cs = resources->programs + i;
            if (!cs && queue && queue->link_program)
                cs = queue->link_program(cs_bound);
            if (!cs || !cs->compute || cs->serial != cs_serial || !cs->host) {
                fprintf(stderr, "compute program unavailable for %d x %d x %d groups\n", a->x, a->y, a->z);
                goto done;
            }
            const int groups[] = {a->x, a->y, a->z};
            for (unsigned k = 0; k < 3; k++) {
                GLint limit = 0;
                glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, k, &limit);
                if (groups[k] > limit)
                    goto done;
            }
            glUseProgram(cs->host);
            memcpy(bindings.groups, groups, sizeof groups);
            if (!apply_bindings(&bindings, cs, resources, mem, b[0], tex + 1, zero)) {
                fprintf(stderr, "compute bindings unavailable (%zu storage, %zu uniform, %zu texture)\n",
                        cs->stage[0].nssbo, cs->stage[0].nubo, cs->stage[0].ntexture);
                goto done;
            }
            glDispatchCompute(a->x, a->y, a->z);
            glMemoryBarrier(GL_ALL_BARRIER_BITS);
            if (cs->stage[0].nssbo)
                for (unsigned k = 0; k < GL_GUEST_STAGES; k++)
                    bindings.stale[k] = UINT32_MAX;
            bindings.dirty = 1;
            program = NULL;
            break;
        }
        case OP_DRAW_IDX_IND:
        case OP_DRAW_IDX:
        case OP_DRAW: {
            if (!render)
                break;
            if (!frame || !width)
                goto done;
            if (!bound || bound->serial != bound_serial)
                goto done;
            if (!program) {
                for (size_t i = 0; i < resources->nprograms; i++)
                    if (resources->programs[i].guest == bound && resources->programs[i].serial == bound_serial) {
                        program = resources->programs + i;
                        break;
                    }
                if (!program && queue && queue->link_program)
                    program = queue->link_program(bound);
                if (!program || program->compute || program->serial != bound_serial || !program->host)
                    goto done;
                glUseProgram(program->host);
            }
            uint32_t base_instance = 0;
            if (h->op == OP_DRAW) {
                ARG(p_draw);
                base_instance = a->base_instance;
            } else if (h->op == OP_DRAW_IDX) {
                ARG(p_draw_idx);
                base_instance = a->base_instance;
            }
            if (base_instance && !SDL_GL_ExtensionSupported("GL_ARB_base_instance"))
                goto done;
            if (bindings.base_instance != base_instance) {
                bindings.base_instance = base_instance;
                bindings.dirty = 1;
            }
            if (bindings.dirty && !apply_bindings(&bindings, program, resources, mem, b[0], tex + 1, zero)) {
                fprintf(stderr, "GL draw resource binding failed\n");
                goto done;
            }
            for (int j = attrs.n; j < enabled; j++)
                glDisableVertexAttribArray(j);
            enabled = attrs.n;
            for (int j = 0; j < attrs.n; ++j) {
                va_st s;
                memcpy(&s, attrs.st + j, sizeof s);
                if (s.fmt == NVN_FORMAT_NONE) {
                    glDisableVertexAttribArray(j);
                    continue;
                }
                GlAttribute fmt = attribute_format(s.fmt);
                if (!fmt.components || s.stream >= 16) {
                    fprintf(stderr, "unsupported attribute %d format %u stream %u\n", j, s.fmt, s.stream);
                    goto done;
                }
                const vs_st st = streams[s.stream];
                const NVNbufferRange range = ranges[s.stream];
                GLintptr vertex = bind_range(mem, GL_ARRAY_BUFFER, range.address, range.size);
                if (vertex < 0 || !st.stride || st.stride > INT32_MAX || range.size < s.offset + fmt.bytes) {
                    fprintf(stderr,
                            "invalid attribute %d format %u stream %u stride %u offset %u bytes %llu mapped %d\n", j,
                            s.fmt, s.stream, st.stride, s.offset, (unsigned long long)range.size, vertex >= 0);
                    goto done;
                }
                glEnableVertexAttribArray(j);
                glVertexAttribDivisor(j, st.divisor);
                const void *ptr = (void *)(uintptr_t)(vertex + s.offset);
                if (fmt.integer)
                    glVertexAttribIPointer(j, fmt.components, fmt.type, st.stride, ptr);
                else
                    glVertexAttribPointer(j, fmt.components, fmt.type, fmt.normalized, st.stride, ptr);
            }
            if (h->op == OP_DRAW) {
                ARG(p_draw);
                if ((unsigned)a->prim > NVN_DRAW_PRIMITIVE_TRIANGLE_FAN || a->instances < 0 || a->first < 0 ||
                    a->count < 0)
                    goto done;
                if (base_instance)
                    glDrawArraysInstancedBaseInstance(a->prim, a->first, a->count, a->instances ? a->instances : 1,
                                                      base_instance);
                else
                    glDrawArraysInstanced(a->prim, a->first, a->count, a->instances ? a->instances : 1);
            } else if (h->op == OP_DRAW_IDX) {
                ARG(p_draw_idx);
                if ((unsigned)a->prim > NVN_DRAW_PRIMITIVE_TRIANGLE_FAN || a->instances < 0 || (unsigned)a->itype > 2 ||
                    a->count < 0)
                    goto done;
                GLintptr start = bind_range(mem, GL_ELEMENT_ARRAY_BUFFER, a->ibuf, (uint64_t)a->count << a->itype);
                if (start < 0) {
                    fprintf(stderr, "unmapped index data count %d type %d\n", a->count, a->itype);
                    goto done;
                }
                if (base_instance)
                    glDrawElementsInstancedBaseVertexBaseInstance(a->prim, a->count, GL_UNSIGNED_BYTE + 2 * a->itype,
                                                                  (void *)start, a->instances ? a->instances : 1,
                                                                  a->base_vertex, base_instance);
                else
                    glDrawElementsInstancedBaseVertex(a->prim, a->count, GL_UNSIGNED_BYTE + 2 * a->itype, (void *)start,
                                                      a->instances ? a->instances : 1, a->base_vertex);
            } else {
                ARG(p_draw_idx_ind);
                if (a->prim != NVN_DRAW_PRIMITIVE_TRIANGLES || (unsigned)a->itype > 2)
                    goto done;
                GLintptr start = offset(pool, a->ibuf, 1), args = bind_range(mem, GL_COPY_READ_BUFFER, a->ind, 20);
                if (start < 0 || args < 0 || args % 4)
                    goto done;
                // NVN firstIndex is relative to ibuf. Rebase the command instead
                // of duplicating every byte from ibuf to the end of the pool.
                // Read the GL buffer because earlier commands may have written it.
                uint32_t cmd[5] = {0};
                glGetBufferSubData(GL_COPY_READ_BUFFER, args, sizeof cmd, cmd);
                if (!cmd[0] || !cmd[1]) {
                    draws++;
                    break;
                }
                uint64_t unit = 1u << a->itype;
                uint64_t available = (pool->size - start) / unit;
                if ((uint64_t)cmd[2] + cmd[0] > available)
                    goto done;
                uint64_t first = start / unit + cmd[2];
                if (first > UINT32_MAX || start % unit)
                    goto done;
                cmd[2] = (uint32_t)first;
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, b[1]);
                glBindBuffer(GL_DRAW_INDIRECT_BUFFER, b[2]);
                glBufferData(GL_DRAW_INDIRECT_BUFFER, sizeof cmd, cmd, GL_STREAM_DRAW);
                glDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_BYTE + 2 * a->itype, NULL);
            }
            if (has_depth && depth_write)
                bindings.dirty = 1;
            gl_need_tex_barrier = 1;
            draws++;
            break;
        }
        case OP_END:
            if (bytes || (!queue && (!width || !height || !draws)))
                goto done;
            ok = glGetError() == GL_NO_ERROR;
            goto done;
        default:
            fprintf(stderr, "unsupported op %u\n", h->op);
            goto done;
        }
        if (verify_ops && glGetError() != GL_NO_ERROR) {
            fprintf(stderr, "error at op %u\n", h->op);
            goto done;
        }
    }
done:
    if (query) {
        finish_samples(queue, query);
        glDeleteQueries(1, &query);
    }
    if (queue && !ok) {
        fprintf(stderr, "GL replay stopped at record %zu opcode %u after %d draws\n", record, opcode, draws);
        if (current && current->op == opcode) {
            const void *payload = nvn_op_payload(current);
            size_t size = current->size - sizeof *current;
            if (opcode == OP_REPORT_COUNTER && size >= sizeof(p_report_counter))
                fprintf(stderr, "counter type %llu\n", (unsigned long long)((const p_report_counter *)payload)->type);
            if (opcode == OP_BIND_TEX && size >= offsetof(p_bind_handles, h)) {
                const p_bind_handles *p = payload;
                fprintf(stderr, "texture stage %d first %d count %d\n", p->stage, p->first, p->n);
            }
            if (opcode == OP_SET_RT && size >= sizeof(p_set_rt)) {
                const p_set_rt *p = payload;
                fprintf(stderr, "targets %d depth %d first format %d view %d depth view %d\n", p->n, !!p->depth,
                        p->n > 0 && p->color[0] ? p->color[0]->d.format : -1, p->has_cview[0], p->has_dview);
                if (p->depth)
                    fprintf(stderr, "depth format %d target %d %ux%u samples %d\n", p->depth->d.format,
                            p->depth->d.target, p->depth->d.width, p->depth->d.height, p->depth->d.samples);
                if (p->n > 0 && p->color[0]) {
                    const view_t *v = p->cview;
                    fprintf(stderr, "target %d depth %u view format %d layer %u count %u mip %u\n",
                            p->color[0]->d.target, p->color[0]->d.depth, v->set_format ? v->format : -1, v->min_layer,
                            v->nlayers, v->base_level);
                }
            }
            if (opcode == OP_BIND_STATE && size >= sizeof(p_bind_state))
                fprintf(stderr, "state kind %d\n", ((const p_bind_state *)payload)->kind);
            if (opcode == OP_BIND_PROGRAM && size >= sizeof(p_bind_program))
                fprintf(stderr, "program stages %d\n", ((const p_bind_program *)payload)->stages);
        }
    }
    for (unsigned i = 0; i < bindings.touched_units; i++)
        glBindSampler(i, 0);
    for (int st = 0; st < GL_GUEST_STAGES; st++)
        glDeleteBuffers(32, bindings.buffers[st]);
    glActiveTexture(GL_TEXTURE0);
    glUseProgram(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    gl_in_replay = 0;
    gl_bound_fbo = 0;
    gl_bound_depth_tex = 0;
    glDeleteFramebuffers(1, &multi);
    glDeleteFramebuffers(1, &depth_fb);
    glDeleteVertexArrays(1, &vao);
    glDeleteBuffers(1, b);
    glDeleteBuffers(1, b + 2);
    glDeleteTextures(5, tex + 1);
    ok = glGetError() == GL_NO_ERROR && ok;
    if (queue) {
        for (int i = 0; i < colors; i++)
            if (attachments[i] != SIZE_MAX)
                queue->targets[attachments[i]].valid = ok;
    } else if (frame)
        frame->valid = ok;
    return ok;
}
int gl_frame_submit(GlFrame *frame, const op_hdr *first, size_t bytes, const GlResources *resources,
                    const GlPool *storage) {
    return frame && replay(NULL, frame, first, bytes, resources, storage);
}
int gl_queue_stream(GlQueue *q, const op_hdr *first, size_t bytes, const GlResources *resources,
                    const GlPool *storage) {
    return q && replay(q, NULL, first, bytes, resources, storage);
}
uint64_t gl_queue_submit(GlQueue *q, const uint64_t *handles, int n, const GlResources *resources,
                         const GlPool *storage) {
    if (!q || n < 0 || (n && !handles))
        return 0;
    for (int i = 0; i < n; i++) {
        size_t bytes = nvn_handle_bytes(handles[i]);
        if (!bytes || !gl_queue_stream(q, nvn_op_first(handles[i]), bytes, resources, storage))
            return 0;
    }
    glFinish();

    if (glGetError() != GL_NO_ERROR)
        return 0;
    for (size_t i = 0; i < q->recycled_count; i++)
        q->recycled[i].ready = 1;
    return ++q->completed;
}

int submit_gl(const op_hdr *first, size_t bytes, const GlResources *resources, const GlPool *storage, uint32_t *pixels,
              size_t capacity) {
    GlFrame frame = {0};
    int ok = pixels && gl_frame_submit(&frame, first, bytes, resources, storage) &&
             (size_t)frame.width <= capacity / frame.height;
    if (ok) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, frame.fb);
        glReadPixels(0, 0, frame.width, frame.height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        ok = glGetError() == GL_NO_ERROR;
    }
    gl_frame_fini(&frame);
    return ok;
}
