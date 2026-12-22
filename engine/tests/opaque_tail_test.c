// cc -std=c11 -Wall -Wextra -Werror tests/opaque_tail_test.c -o /tmp/test-opaque && /tmp/test-opaque
#include <assert.h>
#include <stdint.h>
#include "../runtime/opaque_tail.h"

#define INST(n, op) ((n##u << 16) | (op))
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

// Synthetic instruction stream in the form consumed by reflection. Locations
// are supplied separately, as in gfx_shader.c. No game or driver required.
int main(void) {
    int32_t locations[32] = {[8] = 1, [9] = 6};
    uint32_t w[] = {
        0x07230203, 0x10000, 0, 32, 0,
        INST(5, 15), 4, 10, 0x6e69616d, 0, // fragment main
        INST(3, 22), 1, 32, INST(4, 21), 2, 32, 1,
        INST(4, 23), 3, 1, 4, INST(4, 32), 4, 3, 3,
        INST(4, 43), 1, 5, 0x3f800000, // float 1
        INST(4, 43), 2, 6, 3, INST(4, 43), 2, 7, 0,
        INST(4, 59), 4, 8, 3, INST(4, 59), 4, 9, 3,
        INST(5, 54), 20, 10, 0, 21, INST(2, 248), 11,
        INST(5, 65), 22, 12, 8, 6, INST(3, 62), 12, 5,
        INST(5, 65), 22, 13, 9, 7, INST(4, 61), 2, 14, 23,
        INST(4, 124), 1, 15, 14, INST(3, 62), 13, 15,
        INST(5, 65), 22, 16, 9, 6, INST(3, 62), 16, 5,
        INST(1, 253), INST(1, 56)
    };
    const uint64_t n = COUNT(w);
    assert(opaque_tail(w, n, locations, 32) == 0x21);
    for (uint64_t i = 0; i < n; i++) assert(!opaque_tail(w, i, locations, 32));
    w[n-3] = 15; // variable alpha on the second target
    assert(opaque_tail(w, n, locations, 32) == 1);
    w[n-3] = 5;
    w[n-6] = 7; // red instead of alpha
    assert(opaque_tail(w, n, locations, 32) == 1);
    w[n-6] = 14; // dynamic index could overwrite any component
    assert(!opaque_tail(w, n, locations, 32));
    w[n-6] = 6;
    w[n-7] = 8; // overwrite alpha of the first target
    w[n-3] = 15;
    assert(!opaque_tail(w, n, locations, 32));
    w[n-7] = 9;
    w[n-3] = 5;
    w[n-5] = INST(3, 253); // unexpected return
    assert(!opaque_tail(w, n, locations, 32));
    w[n-5] = 0;
    assert(!opaque_tail(w, n, locations, 32));
    return 0;
}
