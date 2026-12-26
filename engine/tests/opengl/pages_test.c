#include "gl_pages.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    GlPagePool *head = NULL;
    const size_t size = NVN_VPOOL_PAGE;
    pool_t v = {.flags = NVN_MEMORY_POOL_FLAGS_VIRTUAL, .size = 3 * size, .mem = (void *)0x1000000};
    pool_t p = {.flags = NVN_MEMORY_POOL_FLAGS_PHYSICAL, .size = 2 * size, .mem = (void *)0x2000000};
    assert(gl_pages_init(&head, &p) && gl_pages_init(&head, &v));
    assert(!gl_pages_init(&head, &p));
    nvn_mapping_t req[2] = {{.physical_pool = (NVNmemoryPool *)&p, .physical_offset = size, .size = size},
                            {.physical_pool = (NVNmemoryPool *)&p, .virtual_offset = size, .size = size}};
    assert(gl_pages_map(head, &v, 2, req));
    uintptr_t base = (uintptr_t)v.mem, physical = (uintptr_t)p.mem;
    unsigned char input[] = {1, 2, 3, 4}, out[4] = {0};
    assert(gl_pages_transfer(head, base + size - 2, input, 4, 1));
    assert(gl_pages_transfer(head, physical, out, 2, 0) && out[0] == 3 && out[1] == 4);
    assert(gl_pages_transfer(head, physical + 2 * size - 2, out, 2, 0) && out[0] == 1 && out[1] == 2);
    req[0].physical_pool = NULL;
    req[1].size = 3 * size;
    assert(!gl_pages_map(head, &v, 2, req));
    assert(gl_pages_transfer(head, base + size - 2, out, 4, 0) && !memcmp(input, out, 4));
    assert(gl_pages_map(head, &v, 1, req));
    assert(gl_pages_transfer(head, base + size - 2, out, 4, 0) && !out[0] && !out[1] && out[2] == 3 && out[3] == 4);
    req[1].size = size;
    req[1].virtual_offset = 0;
    assert(gl_pages_map(head, &v, 1, req + 1));
    assert(gl_pages_transfer(head, base, out, 2, 0) && out[0] == 3 && out[1] == 4);
    assert(!gl_pages_transfer(head, base + 3 * size - 1, out, 4, 0));
    gl_pages_release(&head, &p);
    assert(gl_pages_transfer(head, base, out, 2, 0) && !out[0] && !out[1]);
    gl_pages_release(&head, &v);
    assert(!head);
    puts("GL page mapping checks passed");
}
