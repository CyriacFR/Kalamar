#pragma once
#include "nvn_api.h"
#include <stdlib.h>
#include <string.h>

// Caller serializes pool lifetime, mapping changes and transfers. Never use
// the guest's game_mem as storage for GPU-only physical allocations.
typedef struct GlPagePool GlPagePool;
typedef struct {
    GlPagePool *pool;
    size_t index;
} GlPageRef;
struct GlPagePool {
    const pool_t *key;
    uintptr_t base;
    size_t count;
    GlPageRef *refs;
    uint8_t **pages;
    GlPagePool *next;
};
static GlPagePool *gl_pages_find(GlPagePool *head, const pool_t *key) {
    for (; head; head = head->next)
        if (head->key == key)
            return head;
    return NULL;
}
static int gl_pages_init(GlPagePool **head, const pool_t *key) {
    int virt = !!(key->flags & NVN_MEMORY_POOL_FLAGS_VIRTUAL);
    int phys = !!(key->flags & NVN_MEMORY_POOL_FLAGS_PHYSICAL);
    if (!virt && !phys)
        return 1;
    if (virt == phys || !key->size || key->size % NVN_VPOOL_PAGE || gl_pages_find(*head, key))
        return 0;
    GlPagePool *p = calloc(1, sizeof *p);
    if (!p)
        return 0;
    p->key = key;
    p->base = (uintptr_t)key->mem;
    p->count = key->size / NVN_VPOOL_PAGE;
    if (virt)
        p->refs = calloc(p->count, sizeof *p->refs);
    else
        p->pages = calloc(p->count, sizeof *p->pages);
    if (!p->refs && !p->pages) {
        free(p);
        return 0;
    }
    p->next = *head;
    *head = p;
    return 1;
}
static void gl_pages_release(GlPagePool **head, const pool_t *key) {
    GlPagePool **at = head;
    while (*at && (*at)->key != key)
        at = &(*at)->next;
    if (!*at)
        return;
    GlPagePool *p = *at;
    *at = p->next;
    if (p->pages) {
        for (GlPagePool *v = *head; v; v = v->next)
            if (v->refs)
                for (size_t i = 0; i < v->count; i++)
                    if (v->refs[i].pool == p)
                        v->refs[i] = (GlPageRef){0};
        for (size_t i = 0; i < p->count; i++)
            free(p->pages[i]);
    }
    free(p->pages);
    free(p->refs);
    free(p);
}
static int gl_pages_map(GlPagePool *head, const pool_t *key, int n, const nvn_mapping_t *r) {
    GlPagePool *v = gl_pages_find(head, key);
    if (!v || !v->refs || n < 0 || (n && !r))
        return 0;
    // Validate the entire batch before changing any mappings.
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < n; i++) {
            const nvn_mapping_t *m = r + i;
            GlPagePool *p = gl_pages_find(head, (const pool_t *)m->physical_pool);
            if (m->physical_pool && (!p || !p->pages))
                return 0;
            if (m->virtual_offset < 0 || m->physical_offset < 0 || !m->size ||
                ((m->virtual_offset | m->physical_offset | m->size) % NVN_VPOOL_PAGE))
                return 0;
            size_t first = m->virtual_offset / NVN_VPOOL_PAGE, src = m->physical_offset / NVN_VPOOL_PAGE;
            size_t count = m->size / NVN_VPOOL_PAGE;
            if (first > v->count || count > v->count - first || (p && (src > p->count || count > p->count - src)))
                return 0;
            if (pass)
                for (size_t j = 0; j < count; j++)
                    v->refs[first + j] = (GlPageRef){p, src + j};
        }
    return 1;
}
static int gl_pages_transfer(GlPagePool *head, uintptr_t addr, void *data, size_t size, int write) {
    GlPagePool *v = head;
    while (v && addr - v->base >= v->count * NVN_VPOOL_PAGE)
        v = v->next;
    if (!v || !data || size > v->count * NVN_VPOOL_PAGE - (addr - v->base))
        return 0;
    size_t at = addr - v->base;
    uint8_t *bytes = data;
    while (size) {
        size_t i = at / NVN_VPOOL_PAGE, off = at % NVN_VPOOL_PAGE, n = NVN_VPOOL_PAGE - off;
        if (n > size)
            n = size;
        GlPageRef page = v->refs ? v->refs[i] : (GlPageRef){v, i};
        uint8_t **slot = page.pool ? &page.pool->pages[page.index] : NULL;
        if (write && slot) {
            if (!*slot && !(*slot = calloc(1, NVN_VPOOL_PAGE)))
                return 0;
            memcpy(*slot + off, bytes, n);
        } else if (!write) {
            if (slot && *slot)
                memcpy(bytes, *slot + off, n);
            else
                memset(bytes, 0, n);
        }
        at += n;
        bytes += n;
        size -= n;
    }
    return 1;
}
