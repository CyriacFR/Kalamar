// Synthetic command streams only. No game files, shader cache or Vulkan driver.
#include "nvn_api.h"
#include <stdlib.h>
#include <stdio.h>
#define TEX_W 256
#define TEX_H 144
static uint8_t *put(uint8_t *dst, uint32_t op, const void *data, uint32_t bytes) {
    op_hdr h = {op, (uint32_t)((sizeof h + bytes + 7) & ~7u)};
    memset(dst, 0, h.size);
    memcpy(dst, &h, sizeof h);
    if (bytes)
        memcpy(dst + sizeof h, data, bytes);
    return dst + h.size;
}
#include <openssl/sha.h>
#include <stdarg.h>
#include "gl_replay.h"
// The completion-only submit below must never dereference a guest handle.
uint64_t nvn_handle_bytes(uint64_t handle) { abort(); }
uint64_t kern_now_ns(void) { return SDL_GetTicksNS(); }
void rt_sha256(const void *p, size_t n, uint8_t out[32]) { SHA256(p, n, out); }
const char *cfg_get(const char *name) { return getenv(name); }
void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}
void rt_fatal(const char *fmt, ...) {
    fprintf(stderr, "%s\n", fmt);
    abort();
}
static const GfxShader *load_shader(const char *path, const char *json) {
    size_t size = 0;
    uint32_t *code = SDL_LoadFile(path, &size);
    const GfxShader *s = code && !(size % 4) && json ? gfx_shader_own(code, size / 4, json) : NULL;
    SDL_free(code);
    return s;
}
static GlPool secondary;
// A report to the secondary pool lets the test inspect the active depth attachment
// during replay, before the next render target replaces it.
static GlQueue *probe_queue;
static uint64_t probe_address;
static int depth_checked;
static const GlPool *test_resolve(uint64_t address, uint64_t size) {
    if (probe_queue && address == probe_address) {
        GlDepth *z = probe_queue->depths;
        while (z && z->serial != 406)
            z = z->next;
        if (!z)
            return NULL;
        GLint major = 0, minor = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &major);
        glGetIntegerv(GL_MINOR_VERSION, &minor);
        int available = ((major > 4 || (major == 4 && minor >= 5) || SDL_GL_ExtensionSupported("GL_ARB_texture_barrier")) &&
                         SDL_GL_GetProcAddress("glTextureBarrier")) ||
                        (SDL_GL_ExtensionSupported("GL_NV_texture_barrier") && SDL_GL_GetProcAddress("glTextureBarrierNV"));
        const char *flag = getenv("GL_TEX_BARRIER");
        int direct = available && flag && !strcmp(flag, "1");
        GLuint image = gl_depth_source(z);
        if (!image || image != (direct ? z->texture : z->snapshot) || gl_depth_source(z) != image)
            return NULL;
        depth_checked = 1;
        puts(direct ? "in-replay depth barrier passed" : "in-replay depth snapshot passed");
    }
    return &secondary;
}
int main(void) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL video initialization failed: %s\n", SDL_GetError());
        return 2;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_Window *w = SDL_CreateWindow("Replay", 256, 144, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    SDL_GLContext context = w ? SDL_GL_CreateContext(w) : NULL;
    if (!context) {
        fprintf(stderr, "SDL OpenGL %s creation failed: %s\n", w ? "context" : "window", SDL_GetError());
        if (w)
            SDL_DestroyWindow(w);
        SDL_Quit();
        return 2;
    }
#ifdef GL_REPLAY_TEST
    extern int gl_test_high_unit(void);
    if (!gl_test_high_unit())
        return 106;
#endif
    if (!SDL_GL_ExtensionSupported("GL_ARB_clip_control")) {
        fprintf(stderr, "OpenGL replay requires GL_ARB_clip_control on %s\n", glGetString(GL_RENDERER));
        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(w);
        SDL_Quit();
        return 2;
    }
    puts((const char *)glGetString(GL_RENDERER));
    printf("GL %s, compute extension %d\n", glGetString(GL_VERSION),
           SDL_GL_ExtensionSupported("GL_ARB_compute_shader"));
    static prog_t compute_shader = {.serial = 22};
    const GfxShader *cs =
        load_shader("dispatch.spv", "{\"stage\":\"cs\",\"cbufs\":[{\"binding\":5,\"slot\":7},{\"binding\":8,\"slot\":8},"
                                    "{\"binding\":6,\"slot\":0},{\"binding\":7,\"slot\":1}],"
                                    "\"sbufs\":[{\"binding\":3,\"slot\":0,\"cb_slot\":0,\"cb_offset\":204}]}");
    GlProgram programs[1] = {0};
    int can_compute = SDL_GL_ExtensionSupported("GL_ARB_compute_shader");
    if (gl_compute_link(programs, &compute_shader, cs) != can_compute)
        return 82;
    if (!can_compute)
        puts("compute unsupported, rejected before dispatch");
    if (can_compute) {
        GLuint *constants = &programs[0].stage[0].constants;
        glGenBuffers(1, constants);
        glBindBuffer(GL_UNIFORM_BUFFER, *constants);
        glBufferData(GL_UNIFORM_BUFFER, 16, (uint32_t[]){421, 0, 0, 0}, GL_STATIC_DRAW);
    }
    GlResources pair = {.programs = programs, .nprograms = 1};
    static _Alignas(8) uint8_t mem[0xc0000];
    pool_t pool = {.mem = mem, .size = sizeof mem};
    tex_t color = {.d = {.width = TEX_W, .height = TEX_H, .format = NVN_FORMAT_RGBA8, .target = NVN_TEXTURE_TARGET_2D}};
    GlPool storage = {0};
    uint32_t base_value = 781;
    memcpy(mem + 0xb3000, &base_value, 4);
    memset(mem + 0xb3010, 0x55, 16);
    uint32_t *results = (uint32_t *)(mem + 0xb4000);
    memset(results - 1, 0xa5, 98 * 4);
    if (!gl_pool_init(&storage, &pool))
        return 13;
    if (gl_pool_written(&storage, (uintptr_t)mem + sizeof mem - 1, 2) || gl_pool_read(&storage, (uintptr_t)mem - 1, 1))
        return 14;
    color.serial = 42;
    {
        GlQueue queue = {.resolve = test_resolve};
        static _Alignas(8) uint8_t scratch[128];
        pool_t second = {.mem = scratch, .size = sizeof scratch};
        if (!gl_pool_init(&secondary, &second))
            return 39;
        static _Alignas(8) uint8_t pre[512], ops[32768];
        dpool_t descriptors = {.pool = &pool, .n = 32};
        p_set_pool desc = {&descriptors};
        p_report_counter counter = {NVN_COUNTER_TYPE_TIMESTAMP, (uintptr_t)(mem + 0xb1000)};
        uint8_t *a = put(pre, OP_BEGIN, NULL, 0);
        p_bind_program comp = {&compute_shader, NVN_SHADER_STAGE_COMPUTE_BIT};
        p_bind_buf input = {NVN_SHADER_STAGE_COMPUTE, 4, (uintptr_t)(mem + 0xb3000), 16};
        p_bind_buf output = {NVN_SHADER_STAGE_COMPUTE, 2, (uintptr_t)results, 96 * 4};
        p_dispatch dispatch = {.x = 3, .y = 2, .z = 2};
        if (can_compute) {
            a = put(a, OP_BIND_PROGRAM, &comp, sizeof comp);
            a = put(a, OP_BIND_UBO, &input, sizeof input);
            p_bind_buf full = {NVN_SHADER_STAGE_COMPUTE, 5, (uintptr_t)(mem + 0xb3000), 16};
            a = put(a, OP_BIND_UBO, &full, sizeof full);
            a = put(a, OP_BIND_SSBO, &output, sizeof output);
            a = put(a, OP_DISPATCH, &dispatch, sizeof dispatch);
        }
        a = put(a, OP_REPORT_COUNTER, &counter, sizeof counter);
        a = put(a, OP_SET_SAMP_POOL, &desc, sizeof desc);
        a = put(a, OP_SET_TEX_POOL, &desc, sizeof desc);
        counter.addr = (uintptr_t)scratch;
        a = put(a, OP_REPORT_COUNTER, &counter, sizeof counter);
        a = put(a, OP_END, NULL, 0);
        tex_t targets[12];
        uint8_t *b = put(ops, OP_BEGIN, NULL, 0);
        for (int i = 0; i < 12; i++) {
            targets[i] = color;
            targets[i].serial = 100 + i;
            p_set_rt rt = {.n = 1, .color = {targets + i}};
            p_clear_color clear = {.mask = 15, .rgba = {i / 255.f, 0, 1, 1}};
            b = put(b, OP_SET_RT, &rt, sizeof rt);
            b = put(b, OP_CLEAR_COLOR, &clear, sizeof clear);
        }
        p_set_rt six = {.n = 6};
        for (int i = 0; i < 6; i++)
            six.color[i] = targets + 5 - i;
        b = put(b, OP_SET_RT, &six, sizeof six);
        for (int i = 0; i < 6; i++) {
            p_clear_color green = {.index = i, .mask = 2, .rgba = {1, (i + 1) / 255.f, 0, 0}};
            b = put(b, OP_CLEAR_COLOR, &green, sizeof green);
        }
        p_set_rt sparse = {.n = 8, .color = {[2] = targets + 6, [7] = targets + 7}};
        b = put(b, OP_SET_RT, &sparse, sizeof sparse);
        for (int i = 2; i <= 7; i += 5) {
            p_clear_color green = {.index = i, .mask = 2, .rgba = {0, (i + 10) / 255.f, 0, 0}};
            b = put(b, OP_CLEAR_COLOR, &green, sizeof green);
        }
        p_set_rt revisit = {.n = 1, .color = {targets}};
        tex_t shared_depth = color;
        shared_depth.serial = 401;
        shared_depth.d.format = NVN_FORMAT_DEPTH24_STENCIL8;
        revisit.depth = &shared_depth;
        revisit.has_dview = 1;
        revisit.dview = (view_t){.set_levels = 1, .nlevels = 1};
        b = put(b, OP_SET_RT, &revisit, sizeof revisit);
        p_clear_ds depth_clear = {.depth = .25f, .depth_mask = 1, .stencil = 0xa5, .stencil_mask = 255};
        b = put(b, OP_CLEAR_DS, &depth_clear, sizeof depth_clear);
        // A disabled pass must preserve both aspects for subsequent draws.
        p_flag disable_render = {.value = 0}, enable_render = {.value = 1};
        p_clear_ds suppressed = {.depth = 1.f, .depth_mask = 1, .stencil = 0, .stencil_mask = 255};
        b = put(b, OP_RENDER_ENABLE, &disable_render, sizeof disable_render);
        b = put(b, OP_CLEAR_DS, &suppressed, sizeof suppressed);
        b = put(b, OP_RENDER_ENABLE, &enable_render, sizeof enable_render);
        revisit.color[0] = targets + 1;
        b = put(b, OP_SET_RT, &revisit, sizeof revisit);
        depth_clear.depth_mask = 0;
        depth_clear.stencil_mask = 15;
        depth_clear.stencil = 0x3c;
        b = put(b, OP_CLEAR_DS, &depth_clear, sizeof depth_clear);
        tex_t normal = color;
        normal.serial = 408;
        normal.d.format = NVN_FORMAT_RGBA8SN;
        p_set_rt sparse_normal = {.n = 8, .color = {[3] = targets + 1, [7] = &normal}, .depth = &shared_depth};
        p_clear_color signed_normal = {.index = 7, .mask = 15, .rgba = {-1.f, -.5f, .5f, 1.f}};
        b = put(b, OP_SET_RT, &sparse_normal, sizeof sparse_normal);
        p_clear_color unused = {.index = 0, .mask = 15, .rgba = {1, 1, 1, 1}};
        b = put(b, OP_CLEAR_COLOR, &unused, sizeof unused);
        b = put(b, OP_CLEAR_COLOR, &signed_normal, sizeof signed_normal);
        tex_t velocity = color;
        velocity.serial = 400;
        velocity.d.format = NVN_FORMAT_RG16F;
        tex_t shadow = color;
        tex_t scene_z = color;
        scene_z.serial = 406;
        scene_z.d.format = NVN_FORMAT_DEPTH32F;
        p_set_rt scene_depth = {.n = 8, .depth = &scene_z};
        p_clear_ds scene_clear = {.depth = .1875f, .depth_mask = 1};
        b = put(b, OP_SET_RT, &scene_depth, sizeof scene_depth);
        unused.index = 7;
        b = put(b, OP_CLEAR_COLOR, &unused, sizeof unused);
        b = put(b, OP_CLEAR_DS, &scene_clear, sizeof scene_clear);
        probe_queue = &queue;
        probe_address = (uintptr_t)(scratch + 64);
        p_report_counter probe = {NVN_COUNTER_TYPE_TIMESTAMP_TOP, probe_address};
        b = put(b, OP_REPORT_COUNTER, &probe, sizeof probe);
        shadow.serial = 405;
        shadow.d.format = NVN_FORMAT_DEPTH16;
        shadow.d.target = NVN_TEXTURE_TARGET_2D_ARRAY;
        shadow.d.depth = 3;
        p_set_rt shadow_rt = {
            .depth = &shadow, .has_dview = 1, .dview = {.set_layers = 1, .min_layer = 2, .nlayers = 1}};
        for (unsigned layer = 0; layer < 3; layer++) {
            shadow_rt.dview.min_layer = layer;
            p_clear_ds shadow_clear = {.depth = .125f + .25f * layer, .depth_mask = 1};
            b = put(b, OP_SET_RT, &shadow_rt, sizeof shadow_rt);
            b = put(b, OP_CLEAR_DS, &shadow_clear, sizeof shadow_clear);
        }
        p_set_rt motion = shadow_rt;
        motion.n = 1;
        motion.color[0] = &velocity;
        p_clear_color signed_values = {.mask = 15, .rgba = {-2.5f, 1.125f, 0, 0}};
        b = put(b, OP_SET_RT, &motion, sizeof motion);
        b = put(b, OP_CLEAR_COLOR, &signed_values, sizeof signed_values);
        tex_t bc = color;
        bc.serial = 404;
        bc.d.width = 7;
        bc.d.height = 5;
        bc.d.format = NVN_FORMAT_RGBA_DXT5_SRGB;
        p_set_rt blocks = {.n = 1, .color = {&bc}, .has_cview = {1}};
        blocks.cview[0] = (view_t){.set_format = 1, .format = NVN_FORMAT_RGBA32UI};
        const GLuint words[] = {255, 0, 0x07e0f800, 0};
        p_clear_color solid = {.mask = 15};
        memcpy(solid.rgba, words, sizeof words);
        b = put(b, OP_SET_RT, &blocks, sizeof blocks);
        b = put(b, OP_CLEAR_COLOR, &solid, sizeof solid);
        tex_t bc4 = bc;
        bc4.serial = 407;
        bc4.d.format = NVN_FORMAT_RGTC1_UNORM;
        blocks.color[0] = &bc4;
        blocks.cview[0].format = NVN_FORMAT_RGBA16UI;
        const GLuint channel[] = {0x23f1, 0x4510, 0x8912, 0xcdab};
        memcpy(solid.rgba, channel, sizeof channel);
        b = put(b, OP_SET_RT, &blocks, sizeof blocks);
        b = put(b, OP_CLEAR_COLOR, &solid, sizeof solid);
        tex_t display = color;
        display.serial = 402;
        p_set_rt srgb = {.n = 1, .color = {&display}, .has_cview = {1}};
        srgb.cview[0] = (view_t){.set_format = 1, .format = NVN_FORMAT_RGBA8_SRGB};
        p_clear_color gray = {.mask = 15, .rgba = {.5f, .5f, .5f, 1}};
        b = put(b, OP_SET_RT, &srgb, sizeof srgb);
        b = put(b, OP_CLEAR_COLOR, &gray, sizeof gray);
        srgb.has_cview[0] = 0;
        b = put(b, OP_SET_RT, &srgb, sizeof srgb);
        tex_t copied = color;
        copied.serial = 403;
        p_copy_t2t copy = {
            .src = &display, .dst = &copied, .sr = {0, 0, 0, TEX_W, TEX_H, 1}, .dr = {0, 0, 0, TEX_W, TEX_H, 1}};
        p_scissor small = {0, 0, 1, 1}, full = {0, 0, TEX_W, TEX_H};
        b = put(b, OP_SCISSOR, &small, sizeof small);
        b = put(b, OP_COPY_T2T, &copy, sizeof copy);
        p_clear_color red_pixel = {.mask = 15, .rgba = {1, 0, 0, 1}};
        b = put(b, OP_CLEAR_COLOR, &red_pixel, sizeof red_pixel);
        b = put(b, OP_SCISSOR, &full, sizeof full);
        tex_t cube = color;
        cube.serial = 300;
        cube.d.target = NVN_TEXTURE_TARGET_CUBEMAP;
        cube.d.depth = 6;
        cube.d.width = cube.d.height = 32;
        cube.d.format = NVN_FORMAT_RGBA16F;
        for (int i = 0; i < 6; i++) {
            p_set_rt rt = {.n = 1, .color = {&cube}, .has_cview = {1}};
            rt.cview[0] = (view_t){.set_layers = 1, .min_layer = i, .nlayers = 1};
            p_clear_color clear = {.mask = 15, .rgba = {i + 1.f, 0, 0, 1}};
            b = put(b, OP_SET_RT, &rt, sizeof rt);
            b = put(b, OP_CLEAR_COLOR, &clear, sizeof clear);
        }
        tex_t packed = color;
        packed.serial = 200;
        packed.d.target = NVN_TEXTURE_TARGET_2D_ARRAY;
        packed.d.format = NVN_FORMAT_RGB10A2;
        packed.d.levels = 2;
        packed.d.depth = 2;
        for (int i = 0; i < 4; i++) {
            p_set_rt rt = {.n = 1, .color = {&packed}, .has_cview = {1}};
            rt.cview[0] = (view_t){
                .set_layers = 1, .min_layer = i % 2, .nlayers = 1, .set_levels = 1, .base_level = i / 2, .nlevels = 1};
            p_clear_color clear = {.mask = 15, .rgba = {(i + 1) / 1023.f, 1, 0, 1}};
            b = put(b, OP_SET_RT, &rt, sizeof rt);
            b = put(b, OP_CLEAR_COLOR, &clear, sizeof clear);
        }
        struct {
            uint64_t dst, size;
            uint32_t value, pad;
        } update = {(uintptr_t)(scratch + 32), 4, 0x1234abcd, 0};
        b = put(b, OP_UPDATE_UB, &update, sizeof update);
        p_copy_b2b transfer = {update.dst, (uintptr_t)(mem + 0xb1040), 4};
        b = put(b, OP_COPY_B2B, &transfer, sizeof transfer);
        b = put(b, OP_END, NULL, 0);
        if (!gl_queue_stream(&queue, (op_hdr *)pre, a - pre, &pair, &storage) ||
            !gl_queue_stream(&queue, (op_hdr *)ops, b - ops, &pair, &storage))
            return 31;
        probe_queue = NULL;
        if (!depth_checked)
            return 90;
        if (can_compute) {
            if (!gl_pool_read(&storage, (uintptr_t)(results - 1), 98 * 4))
                return 83;
            if (results[-1] != 0xa5a5a5a5u || results[96] != 0xa5a5a5a5u)
                return 84;
            for (unsigned i = 0; i < 96; i++)
                if (results[i] != base_value + i % 12 + 100 * (i / 12 % 4) + 10000 * (i / 48)) {
                    fprintf(stderr, "compute mismatch at %u: %u\n", i, results[i]);
                    return 85;
                }
            puts("96 compute results and both guards passed");
        }
        GlFrame *bcframe = gl_queue_target(&queue, 404);
        if (!bcframe || !bcframe->valid || bcframe->width != 2 || bcframe->height != 2)
            return 61;
        GLuint image;
        glGenTextures(1, &image);
        glBindTexture(GL_TEXTURE_2D, image);
        if (!gl_import_blocks(bcframe->fb, GL_TEXTURE_2D, 0, GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT, 7, 5))
            return 62;
        GLuint raw[16] = {0};
        glGetCompressedTexImage(GL_TEXTURE_2D, 0, raw);
        for (int j = 0; j < 4; j++)
            if (memcmp(raw + j * 4, words, sizeof words))
                return 63;
        unsigned char decoded[7 * 5 * 4];
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, decoded);
        for (int j = 0; j < 35; j++)
            if (memcmp(decoded + 4 * j, (unsigned char[]){255, 0, 0, 255}, 4))
                return 64;
        glDeleteTextures(1, &image);
        glGenTextures(1, &image);
        glBindTexture(GL_TEXTURE_2D_ARRAY, image);
        if (gl_import_blocks(bcframe->fb, GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, 7, 5) ||
            gl_import_blocks(bcframe->fb, GL_TEXTURE_2D_ARRAY, 0, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 0, 5))
            return 65;
        if (!gl_import_blocks(bcframe->fb, GL_TEXTURE_2D_ARRAY, 0, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 7, 5))
            return 66;
        memset(raw, 0, sizeof raw);
        glGetCompressedTexImage(GL_TEXTURE_2D_ARRAY, 0, raw);
        for (int j = 0; j < 4; j++)
            if (memcmp(raw + j * 4, words, sizeof words))
                return 67;
        glDeleteTextures(1, &image);
        gl_queue_release(&queue, 404);
        GlFrame *red_blocks = gl_queue_target(&queue, 407);
        if (!red_blocks || red_blocks->format != GL_RGBA16UI || red_blocks->width != 2 || red_blocks->height != 2)
            return 87;
        glGenTextures(1, &image);
        glBindTexture(GL_TEXTURE_2D, image);
        if (!gl_import_blocks(red_blocks->fb, GL_TEXTURE_2D, 0, GL_COMPRESSED_RED_RGTC1, 7, 5))
            return 88;
        GLushort bc4_words[16] = {0};
        glGetCompressedTexImage(GL_TEXTURE_2D, 0, bc4_words);
        for (unsigned i = 0; i < 16; i++)
            if (bc4_words[i] != channel[i % 4])
                return 89;
        glDeleteTextures(1, &image);
        gl_queue_release(&queue, 407);
        GlFrame *norm = gl_queue_target(&queue, 408);
        if (!norm || !norm->valid || norm->format != GL_RGBA8_SNORM)
            return 94;
        glBindFramebuffer(GL_READ_FRAMEBUFFER, norm->fb);
        float nrm[4] = {0};
        // Fixed-point readback would otherwise clamp negative components to zero.
        glClampColor(GL_CLAMP_READ_COLOR, GL_FALSE);
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_FLOAT, nrm);
        glClampColor(GL_CLAMP_READ_COLOR, GL_FIXED_ONLY);
        if (nrm[0] != -1.f || nrm[1] > -.49f || nrm[1] < -.51f ||
            nrm[2] > .51f || nrm[2] < .49f || nrm[3] != 1.f)
            return 95;
        gl_queue_release(&queue, 408);
        puts("signed RGBA8 slot 7 with shared depth passed");
        puts("BC4 exact 64-bit blocks passed");
        puts("BC3 2D and array transfers and 35 decoded pixels passed");
        if (queue.count != 25 || queue.textures.n != 32 || queue.samplers.pool != &pool)
            return 33;
        GlFrame *encoded = gl_queue_target(&queue, 402);
        if (!encoded || !encoded->valid || encoded->format != GL_RGBA8)
            return 54;
        uint8_t pixel[4] = {0};
        glBindFramebuffer(GL_READ_FRAMEBUFFER, encoded->fb);
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
        if (pixel[0] != 255 || pixel[1] || pixel[2])
            return 56;
        glReadPixels(1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
        if (pixel[0] < 187 || pixel[0] > 188 || pixel[1] != pixel[0] || pixel[2] != pixel[0] || pixel[3] != 255) {
            fprintf(stderr, "sRGB view read %u %u %u %u\n", pixel[0], pixel[1], pixel[2], pixel[3]);
            return 55;
        }
        gl_queue_release(&queue, 402);
        GlFrame *dest = gl_queue_target(&queue, 403);
        if (!dest || !dest->valid)
            return 57;
        glBindFramebuffer(GL_READ_FRAMEBUFFER, dest->fb);
        for (int i = 0; i < 2; i++) {
            uint8_t actual[4];
            glReadPixels(i * (TEX_W - 1), i * (TEX_H - 1), 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, actual);
            if (memcmp(pixel, actual, 4))
                return 58;
        }
        gl_queue_release(&queue, 403);
        puts("framebuffer copy and scissor restoration passed");
        puts("sRGB to linear view retained encoded bytes");
        GlFrame *shadow_frame = gl_queue_target(&queue, 400);
        if (!shadow_frame || gl_queue_target(&queue, 405))
            return 68;
        glBindFramebuffer(GL_READ_FRAMEBUFFER, shadow_frame->fb);
        float shadow_value = 0;
        glReadPixels(0, 0, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &shadow_value);
        if (shadow_value < .62498f || shadow_value > .62502f)
            return 69;
        GlDepth *array_z = queue.depths;
        while (array_z && array_z->serial != 405)
            array_z = array_z->next;
        if (!array_z || array_z->layers != 3)
            return 78;
        float *samples = calloc(3 * TEX_W * TEX_H, sizeof *samples);
        if (!samples)
            return 79;
        glBindTexture(GL_TEXTURE_2D_ARRAY, array_z->texture);
        glGetTexImage(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT, GL_FLOAT, samples);
        for (int j = 0; j < 3 * TEX_W * TEX_H; j++) {
            float expected = .125f + .25f * (j / (TEX_W * TEX_H));
            if (!(samples[j] >= expected - .00002f && samples[j] <= expected + .00002f))
                return 80;
        }
        free(samples);
        puts("three distinct D16 shadow layers passed");
        gl_queue_release(&queue, 405);
        puts("depth-only D16 layer retained across passes");
        GlDepth *scene = queue.depths;
        while (scene && scene->serial != 406)
            scene = scene->next;
        if (!scene || !glIsTexture(scene->texture) || scene->format != GL_DEPTH_COMPONENT32F)
            return 70;
        float *values_z = calloc(TEX_W * TEX_H, sizeof *values_z);
        if (!values_z)
            return 71;
        glBindTexture(GL_TEXTURE_2D, scene->texture);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, GL_FLOAT, values_z);
        for (int i = 0; i < TEX_W * TEX_H; i++)
            if (values_z[i] != .1875f)
                return 72;
        GLuint depth_fb;
        glGenFramebuffers(1, &depth_fb);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, depth_fb);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, scene->texture, 0);
        glDrawBuffer(GL_NONE);
        GLuint snapshot = gl_depth_source(scene);
        if (!snapshot || snapshot == scene->texture)
            return 73;
        glDepthMask(GL_TRUE);
        glDisable(GL_SCISSOR_TEST);
        glClearBufferfv(GL_DEPTH, 0, (float[]){.75f});
        glBindTexture(GL_TEXTURE_2D, snapshot);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, GL_FLOAT, values_z);
        for (int i = 0; i < TEX_W * TEX_H; i++)
            if (values_z[i] != .1875f)
                return 74;
        if (gl_depth_source(scene) != snapshot)
            return 75;
        glGetTexImage(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, GL_FLOAT, values_z);
        for (int i = 0; i < TEX_W * TEX_H; i++)
            if (values_z[i] != .75f)
                return 76;
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        if (gl_depth_source(scene) != scene->texture)
            return 77;
        glDeleteFramebuffers(1, &depth_fb);
        puts("depth feedback snapshot isolation and reuse passed");
        free(values_z);
        gl_queue_release(&queue, 406);
        puts("D32F texture exact readback passed");
        if (!queue.depths || queue.depths->next)
            return 51;
        for (int i = 0; i < 2; i++) {
            GlFrame *f = gl_queue_target(&queue, 100 + i);
            if (!f)
                return 52;
            glBindFramebuffer(GL_READ_FRAMEBUFFER, f->fb);
            float depth_value = 0;
            unsigned stencil = 0;
            glReadPixels(0, 0, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &depth_value);
            glReadPixels(0, 0, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_INT, &stencil);
            if (stencil != 0xac || depth_value < .24999f || depth_value > .25001f)
                return 53;
        }
        puts("shared depth and masked stencil passed");
        GlFrame *motion_frame = gl_queue_target(&queue, 400);
        if (!motion_frame || !motion_frame->valid)
            return 49;
        float values[2] = {0};
        glBindFramebuffer(GL_READ_FRAMEBUFFER, motion_frame->fb);
        glReadPixels(0, 0, 1, 1, GL_RG, GL_FLOAT, values);
        if (values[0] != -2.5f || values[1] != 1.125f)
            return 50;
        gl_queue_release(&queue, 400);
        puts("signed RG16F target passed");
        unsigned faces = 0;
        for (size_t i = 0; i < queue.count; i++) {
            GlFrame *f = queue.targets + i;
            if (f->serial != 300)
                continue;
            float red = 0;
            glBindFramebuffer(GL_READ_FRAMEBUFFER, f->fb);
            glReadPixels(0, 0, 1, 1, GL_RED, GL_FLOAT, &red);
            if (f->layer >= 6 || red != 1.f + f->layer)
                return 46;
            faces |= 1u << f->layer;
        }
        if (faces != 63)
            return 47;
        gl_queue_release(&queue, 300);
        puts("six floating-point cube faces passed");
        uint64_t stamps[4];
        memcpy(stamps, mem + 0xb1000, 16);
        memcpy(stamps + 2, scratch, 16);
        if (!stamps[1] || stamps[3] < stamps[1])
            return 34;
        uint32_t value = 0;
        glBindBuffer(GL_COPY_READ_BUFFER, storage.buffer);
        glGetBufferSubData(GL_COPY_READ_BUFFER, 0xb1040, 4, &value);
        if (value != update.value)
            return 35;
        unsigned views = 0;
        for (size_t i = 0; i < queue.count; i++) {
            GlFrame *f = queue.targets + i;
            if (f->serial != 200)
                continue;
            unsigned index = 2 * f->level + f->layer;
            if (index > 3 || f->width != (TEX_W >> f->level) || f->height != (TEX_H >> f->level))
                return 40;
            glBindFramebuffer(GL_READ_FRAMEBUFFER, f->fb);
            glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV, &value);
            if (value != (0xc00ffc00u + index + 1))
                return 41;
            views |= 1u << index;
        }
        gl_queue_release(&queue, 200);
        if (views != 15 || queue.count != 12)
            return 42;
        puts("packed 10-bit mip and layer isolation passed");
        for (int i = 0; i < 12; i++) {
            GlFrame *target = gl_queue_target(&queue, 100 + i);
            if (!target || !target->valid)
                return 36;
            glBindFramebuffer(GL_READ_FRAMEBUFFER, target->fb);
            glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &value);
            unsigned green = i < 6 ? 6 - i : i == 6 ? 12 : i == 7 ? 17 : 0;
            if (value != (0xffff0000u + i + (green << 8)))
                return 37;
            gl_queue_release(&queue, 100 + i);
            if (gl_queue_target(&queue, 100 + i))
                return 38;
        }
        if (!queue.recycled_count || !queue.recycled_bytes || queue.recycled[0].ready)
            return 101;
        GlQueue other = {0};
        if (!gl_queue_submit(&other, NULL, 0, NULL, NULL) || queue.recycled[0].ready)
            return 102;
        gl_queue_fini(&other);
        if (!gl_queue_submit(&queue, NULL, 0, NULL, NULL) || !queue.recycled[0].ready)
            return 103;
        gl_queue_fini(&queue);
        // Simulate full-size storage accounting without allocating 80 MiB on the GPU.
        queue.targets = calloc(1, sizeof *queue.targets);
        for (int i = 0; i < 10; i++) {
            GLuint tex;
            glGenTextures(1, &tex);
            glBindTexture(GL_TEXTURE_2D, tex);
            queue.count = 1;
            queue.targets[0] = (GlFrame){.serial = 1, .color = tex, .width = 2048, .height = 1024, .format = GL_RGBA8};
            gl_queue_release(&queue, 1);
            if (i == 4 && !gl_queue_submit(&queue, NULL, 0, NULL, NULL))
                return 104;
        }
        if (queue.recycled_count != 8 || queue.recycled_bytes != 64u * 1024 * 1024)
            return 105;
        gl_queue_fini(&queue);
        puts("queue isolation, completion and combined render target budget passed");
        puts("six draw buffers with independent masked clears passed");
        puts("sparse color slots 2 and 7 and depth-only pass with eight empty slots passed");
        gl_pool_fini(&secondary);
        puts("queue target reuse, timestamps and uniform update passed");
    }
    // Draw the same triangle from float and packed signed vertices. Check the
    // stencil result separately so an empty frame cannot pass the comparison.
    const GfxShader *vs = load_shader("vert.spv", "{\"stage\":\"vs\"}");
    const GfxShader *fs = load_shader("frag.spv", "{\"stage\":\"ps\"}");
    prog_t graphics = {.serial = 23};
    if (!gl_program_link(programs, &graphics, vs, fs))
        return 90;
    tex_t z = color;
    z.serial = 24;
    z.d.format = NVN_FORMAT_DEPTH24_STENCIL8;
    GlFrame frame = {0};
    uint32_t pixels[2][TEX_W * TEX_H];
    for (int packed = 0; packed < 2; packed++) {
        for (int i = 0; i < 3; i++) {
            int x = i == 0 ? -409 : i == 1 ? 409 : 0, y = i == 2 ? 409 : -409;
            uint32_t bits = (x & 1023) | ((y & 1023) << 10) | (1u << 30);
            float pos[] = {x / 511.f, y / 511.f, 0, 1};
            if (packed)
                memcpy(mem + 16 * i, &bits, 4);
            else
                memcpy(mem + 16 * i, pos, 16);
        }
        if (!gl_pool_written(&storage, (uintptr_t)mem, 48))
            return 91;
        _Alignas(8) uint8_t stream[4096];
        uint8_t *p = put(stream, OP_BEGIN, NULL, 0);
        p_set_rt rt = {.n = 1, .color = {&color}, .depth = &z};
        p_viewports vp = {.n = 1, .v = {{0, 0, TEX_W, TEX_H, 0, 1}}};
        p_bind_program bind = {&graphics, 3};
        p_bind_vattr attrs = {.n = 1};
        va_st attr = {.fmt = packed ? NVN_FORMAT_RGB10A2SN : NVN_FORMAT_RGBA32F};
        memcpy(attrs.st, &attr, sizeof attr);
        p_bind_vstream streams = {.n = 1, .st = {{16, 0}}};
        p_bind_vbuf vb = {.n = 1, .r = {{(uintptr_t)mem, 48}}};
        p_bind_state ds = {.kind = 5};
        ds_st state = {.df = NVN_DEPTH_FUNC_ALWAYS,
                       .st = 1,
                       .sf_f = 8,
                       .sf_b = 8,
                       .fail_f = 1,
                       .fail_b = 1,
                       .zfail_f = 1,
                       .zfail_b = 1,
                       .zpass_f = NVN_STENCIL_OP_REPLACE,
                       .zpass_b = NVN_STENCIL_OP_REPLACE};
        memcpy(ds.bytes, &state, sizeof state);
        p_stencil mask = {.face = 3, .which = 1, .mask = 15}, ref = {.face = 3, .which = 2, .ref = 10};
        p_clear_color clear = {.mask = 15, .rgba = {0, 0, 0, 1}};
        p_clear_ds clear_z = {.stencil = 0xa5, .stencil_mask = 255};
        p_draw draw = {.prim = NVN_DRAW_PRIMITIVE_TRIANGLES, .count = 3};
        p = put(p, OP_SET_RT, &rt, sizeof rt);
        p = put(p, OP_VIEWPORTS, &vp, sizeof vp);
        p = put(p, OP_BIND_PROGRAM, &bind, sizeof bind);
        p = put(p, OP_BIND_VATTR, &attrs, offsetof(p_bind_vattr, st) + sizeof attr);
        p = put(p, OP_BIND_VSTREAM, &streams, offsetof(p_bind_vstream, st) + sizeof(vs_st));
        p = put(p, OP_BIND_VBUF, &vb, offsetof(p_bind_vbuf, r) + sizeof(NVNbufferRange));
        p = put(p, OP_BIND_STATE, &ds, sizeof ds);
        p = put(p, OP_STENCIL, &mask, sizeof mask);
        p = put(p, OP_STENCIL, &ref, sizeof ref);
        p = put(p, OP_CLEAR_COLOR, &clear, sizeof clear);
        p = put(p, OP_CLEAR_DS, &clear_z, sizeof clear_z);
        p = put(p, OP_DRAW, &draw, sizeof draw);
        p = put(p, OP_END, NULL, 0);
        if (!packed) {
            GlQueue counters = {0};
            p_reset_counter reset = {.type = NVN_COUNTER_TYPE_SAMPLES_PASSED};
            p_report_counter report = {.type = reset.type, .addr = (uintptr_t)(mem + 0xb1000)};
            uint64_t first = 0;
            for (int round = 0; round < 3; round++) {
                _Alignas(8) uint8_t counted[sizeof stream + 128];
                uint8_t *end = put(counted, OP_BEGIN, NULL, 0);
                if (round != 1)
                    end = put(end, OP_RESET_COUNTER, &reset, sizeof reset);
                size_t body = p - stream - 2 * sizeof(op_hdr);
                memcpy(end, stream + sizeof(op_hdr), body);
                end = put(end + body, OP_REPORT_COUNTER, &report, sizeof report);
                end = put(end, OP_END, NULL, 0);
                if (!gl_queue_stream(&counters, (op_hdr *)counted, end - counted, &pair, &storage))
                    return 100;
                uint64_t got;
                memcpy(&got, mem + 0xb1000, sizeof got);
                if (!round)
                    first = got;
                if (!first || got != (round == 1 ? 2 : 1) * first)
                    return 101;
            }
            // The same z = -w triangle must disappear in zero-to-one mode.
            // Switch back on the same queue to catch leaked clip state.
            float near_z = -1.f;
            for (int i = 0; i < 3; i++)
                memcpy(mem + 16 * i + 8, &near_z, sizeof near_z);
            if (!gl_pool_written(&storage, (uintptr_t)mem, 48))
                return 102;
            for (int mode = 0; mode < 3; mode++) {
                counters.depth_minus_w = mode == 1;
                uint64_t previous = counters.samples;
                if (!gl_queue_stream(&counters, (op_hdr *)stream, p - stream, &pair, &storage))
                    return 103;
                if (counters.samples - previous != (mode == 1 ? first : 0))
                    return 104;
            }
            near_z = 0.f;
            for (int i = 0; i < 3; i++)
                memcpy(mem + 16 * i + 8, &near_z, sizeof near_z);
            if (!gl_pool_written(&storage, (uintptr_t)mem, 48))
                return 105;
            puts("negative near plane and depth mode switching passed");
            gl_queue_fini(&counters);
            puts("sample counts accumulate across submissions and reset");
        }
        if (!gl_frame_submit(&frame, (op_hdr *)stream, p - stream, &pair, &storage))
            return 92;
        glBindFramebuffer(GL_READ_FRAMEBUFFER, frame.fb);
        glReadPixels(0, 0, TEX_W, TEX_H, GL_RGBA, GL_UNSIGNED_BYTE, pixels[packed]);
        const uint8_t expected[] = {255, 0, 0, 255};
        if (memcmp(&pixels[packed][TEX_W * TEX_H / 2 + TEX_W / 2], expected, sizeof expected))
            return 106;
        const uint8_t preceding[] = {255, 255, 0, 255};
        if (memcmp(&pixels[packed][(TEX_H / 2 - 1) * TEX_W + TEX_W / 2], preceding, sizeof preceding))
            return 107;
        unsigned char center = 0, corner = 0;
        glReadPixels(TEX_W / 2, TEX_H / 2, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, &center);
        glReadPixels(0, 0, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, &corner);
        if (center != 0xaa || corner != 0xa5 || pixels[packed][0] == pixels[packed][TEX_W * TEX_H / 2 + TEX_W / 2])
            return 93;
        if (!gl_frame_present(&frame, &color, NULL, w, 0))
            return 94;
    }
    if (memcmp(pixels[0], pixels[1], sizeof pixels[0]))
        return 95;
    puts("packed positions match float positions, stencil and SDL presentation passed");
    gl_frame_fini(&frame);
    gl_pool_fini(&storage);
    gl_program_fini(programs);
    gfx_shader_release_private(vs);
    gfx_shader_release_private(fs);
    gfx_shader_release_private(cs);
    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(w);
    SDL_Quit();
    return 0;
}
