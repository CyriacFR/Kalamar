#pragma once
#include "gfx.h"
#define GL_GLEXT_PROTOTYPES
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
// One RGBA16UI or RGBA32UI texel stores a complete 64- or 128-bit block.
int gl_import_blocks(GLuint fb, GLenum target, unsigned level, GLenum format, int w, int h);
typedef struct {
    unsigned texture_id, sampler_id;
    GLuint texture, sampler;
    GLenum target;
} GlCombined;
typedef struct {
    const GfxShaderRes *ubo, *texture;
    size_t nubo, ntexture;
    const GfxShaderRes *ssbo;
    size_t nssbo;
    GLuint constants;
} GlStage;
typedef struct {
    const prog_t *guest;
    uint64_t serial;
    GLuint host;
    GlStage stage[2];
    // Required bytes by binding. Unknown and larger binding indices use padded banks.
    GLint uniform_bytes[96];
    int compute;
} GlProgram;
// Both OpenGL shaders must outlive the program, which borrows their reflection.
// Initialize out to zero before first use. A failed relink preserves the old program.
int gl_program_link(GlProgram *out, const prog_t *guest, const GfxShader *vs, const GfxShader *fs);
int gl_compute_link(GlProgram *out, const prog_t *guest, const GfxShader *cs);
void gl_program_fini(GlProgram *p);
typedef struct {
    const GlProgram *programs;
    size_t nprograms;
    const GlCombined *combined;
    size_t count;
} GlResources;

// One mapped CPU pool per GL buffer. The calling thread owns the GL context.
// Keep GPU copies live between submissions and synchronize only written ranges.
typedef struct {
    const pool_t *guest;
    GLuint buffer;
    uint64_t uploaded, downloaded;
} GlPool;
int gl_pool_init(GlPool *p, const pool_t *guest);
void gl_pool_fini(GlPool *p);
int gl_pool_written(GlPool *p, uint64_t addr, uint64_t size);
int gl_pool_read(GlPool *p, uint64_t addr, uint64_t size);
// The caller keeps one zero-initialized target per guest color texture.
typedef struct {
    GLuint fb, color, depth;
    unsigned level, layer;
    GLenum format;
    int width, height, valid;
    uint64_t serial, depth_serial;
    uint64_t revision;
} GlFrame;
typedef struct GlDepth {
    struct GlDepth *next;
    uint64_t serial;
    unsigned layer, level;
    GLuint texture;
    int width, height;
    GLenum format;
    GLuint snapshot;
    unsigned layers;
} GlDepth;
GLuint gl_depth_source(GlDepth *depth);
typedef struct {
    GlFrame *targets;
    // Entries become reusable only after this queue completes a submit.
    struct {
        int width, height;
        GLenum format;
        GLuint texture;
        size_t bytes;
        int ready;
    } recycled[128];
    size_t recycled_count, recycled_bytes;
    GlDepth *depths;
    size_t count, capacity;
    dpool_t textures, samplers;
    uint64_t completed;
    uint64_t samples;
    int count_samples;
    int depth_minus_w; // Set from the device depth mode before submitting.
    // A resolved mirror stays valid through this submission.
    const GlPool *(*resolve)(uint64_t address, uint64_t bytes);
    const GlProgram *(*link_program)(const prog_t *guest);
    int (*combined)(unsigned tid, unsigned sid, GLenum target, GLuint *image, GLuint *sampler);
} GlQueue;
extern uint64_t gl_targets_ver;
GlFrame *gl_queue_target(GlQueue *q, uint64_t serial);
void gl_queue_release(GlQueue *q, uint64_t serial);
void gl_queue_fini(GlQueue *q);
int gl_queue_stream(GlQueue *q, const op_hdr *first, size_t bytes, const GlResources *resources, const GlPool *storage);
uint64_t gl_queue_submit(GlQueue *q, const uint64_t *handles, int n, const GlResources *resources,
                         const GlPool *storage);
void gl_frame_fini(GlFrame *frame);
int gl_frame_submit(GlFrame *frame, const op_hdr *first, size_t bytes, const GlResources *resources,
                    const GlPool *storage);
int gl_frame_blit(const GlFrame *frame, const tex_t *source, const int crop[4], int w, int h, int stretch);
int gl_frame_present(const GlFrame *frame, const tex_t *source, const int crop[4], SDL_Window *window, int stretch);
int submit_gl(const op_hdr *first, size_t bytes, const GlResources *resources, const GlPool *storage, uint32_t *pixels,
              size_t capacity);
