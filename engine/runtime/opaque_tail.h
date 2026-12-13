#include <stdint.h>

// Recognize the translator's scalar output stores in the final straight-line
// block. Only a single function with a single return qualifies. Forget all
// proofs on control flow or an unrecognized write. IDs are nonzero in SPIR-V.
static uint32_t opaque_tail(const uint32_t *w, uint64_t n, const int32_t *loc, uint32_t bound) {
    enum {
        OpEntryPoint = 15, OpDecorate = 71, OpTypeFloat = 22,
        OpTypeInt = 21, OpTypeVector = 23, OpTypePointer = 32,
        OpConstant = 43, OpVariable = 59, OpFunction = 54,
        OpReturn = 253, OpLoad = 61, OpBitcast = 124,
        OpAccessChain = 65, OpStore = 62, OpFunctionEnd = 56
    };
    uint32_t f32 = 0, i32 = 0, vec4 = 0, ptr = 0, one = 0, index[4] = {0};
    uint32_t outputs[8] = {0}, mask = 0, in_function = 0, entry = 0;
    uint32_t address = 0, base = 0, component = 0;
    for (uint64_t i = 5; i < n;) {
        uint32_t op = w[i] & 65535, len = w[i] >> 16;
        if (!len || len > n - i) return 0;
        const uint32_t *a = w + i + 1;
        i += len;
        if (!in_function) {
            if (op == OpEntryPoint && len >= 4 && a[0] == 4) entry = a[1]; // Fragment
            if (op == OpDecorate && len >= 3 && (a[1] == 31 || a[1] == 32)) return 0; // Component, Index
            if (op == OpTypeFloat && len == 3 && a[1] == 32) f32 = a[0];
            if (op == OpTypeInt && len == 4 && a[1] == 32 && a[2]) i32 = a[0];
            if (op == OpTypeVector && len == 4 && a[1] == f32 && a[2] == 4) vec4 = a[0];
            if (op == OpTypePointer && len == 4 && a[1] == 3 && a[2] == vec4) ptr = a[0];
            if (op == OpConstant && len == 4) {
                if (a[0] == f32 && a[2] == 0x3f800000) one = a[1];
                if (a[0] == i32 && a[2] < 4) index[a[2]] = a[1];
            }
            if (op == OpVariable && len >= 4 && a[0] == ptr && a[2] == 3 && a[1] < bound &&
                loc[a[1]] > 0 && loc[a[1]] <= 8) outputs[loc[a[1]] - 1] = a[1];
            if (op == OpFunction) {
                if (len != 5 || !entry || a[1] != entry || !one || !index[3]) return 0;
                in_function = 1;
            }
            continue;
        }
        if (op == OpFunction) return 0;
        if (op == OpReturn) return len == 1 && i + 1 == n && w[i] == ((1u << 16) | OpFunctionEnd) ? mask : 0;
        if (op == OpLoad || op == OpBitcast) continue; // Load, Bitcast
        if (op == OpAccessChain && len == 5) {
            address = a[1], base = a[2], component = a[3];
            continue;
        }
        if (op == OpStore && len == 3 && address && a[0] == address) {
            unsigned l = 0;
            while (l < 8 && outputs[l] != base) l++;
            if (l < 8 && base && component == index[3]) {
                if (a[1] == one) mask |= 1u << l;
                else mask &= ~(1u << l);
            } else if (l == 8 || !component || (component != index[0] && component != index[1] && component != index[2])) mask = 0;
        } else mask = 0;
        address = 0;
    }
    return 0;
}
