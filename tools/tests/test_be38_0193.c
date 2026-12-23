/* Built by run_0193.py against the same extracted lift as 0192. */
#define main be38_0192_main
#include "test_be38_0192.c"
#undef main

enum be38_pattern193 { UNIFORM193, FIRST193, LAST193, CYCLE193, PATTERNS193 };
enum be38_data193 {
    NORMAL193, SMALL193, NEAR_MAX193, OVERFLOW193, EXTENDED_LAST193,
    EXTENDED_ACC193, DATA_CASES193
};
static const unsigned masks193[] = {0, 1, 2, 4, 8, 15};

/* The test adapter is linked only in the offline fixture. */
void test_masks193(u128 selector, unsigned n, uint8_t bits[32], uint64_t active[5]);

static void selectors193(void)
{
    unsigned checked = 0;
    for (unsigned row = 0; row < 258u; ++row) {
        u128 selector;
        memset(&selector, row & 1u ? 0xff : 0, sizeof selector);
        if (row < 256u) selector._u32[row / 64u] ^= 1u << ((row >> 1) & 31u);
        for (unsigned n = 1; n <= 64; ++n) {
            uint8_t bits[32];
            uint64_t actual[5], expected[5] = {0, 1, 1, 1, 1};
            test_masks193(selector, n, bits, actual);
            u128 rot = selector;
            for (unsigned i = 0; i < n; ++i) {
                const unsigned b = rot._u32[0] & 15u;
                VERIFY(bits[i & 31u] == b);
                expected[0] |= UINT64_C(1) << i;
                for (unsigned j = 0; j < 4u; ++j)
                    if (b & (8u >> j)) expected[j + 1u] |= UINT64_C(1) << i;
                rot = spu_rotqbii_ref(rot, 4);
            }
            VERIFY(!memcmp(actual, expected, sizeof expected));
            ++checked;
        }
    }
    printf("SELECTOR193 CASES=%u DIFFS=0\n", checked);
}

static unsigned mask193(unsigned pattern, unsigned mask_index, unsigned n, unsigned step)
{
    const unsigned slot = step & 31u;
    switch (pattern) {
    case FIRST193: return slot == 0u ? masks193[mask_index] : 0u;
    case LAST193: return slot == ((n - 1u) & 31u) ? masks193[mask_index] : 0u;
    case CYCLE193: return masks193[(slot + mask_index) % 6u];
    default: return masks193[mask_index];
    }
}

static void store193(uint32_t address, uint32_t value)
{
    const uint32_t be = SPU_BSWAP32(value);
    memcpy(state.ls + address, &be, sizeof be);
}

static void seed193(unsigned n, unsigned pattern, unsigned mask_index, unsigned data)
{
    static const uint32_t small_values[] = {
        0x00000000u, 0x80000000u, 0x00000001u, 0x80000001u,
        0x007fffffu, 0x807fffffu, 0x00800000u, 0x80800000u,
        0x00800001u, 0x80800001u
    };
    be38_seed(trial & ~1u, n, 0);
    state.host_depth = trial & 1u;
    state.gpr[0] = spu_link(0x09B7Cu);

    u128 rotation = {0};
    for (unsigned slot = 0; slot < 32u; ++slot) {
        const unsigned word = ((slot + 7u) / 8u) & 3u;
        const unsigned shift = ((8u - (slot & 7u)) & 7u) * 4u;
        rotation._u32[word] |= (uint32_t)mask193(pattern, mask_index, n, slot) << shift;
    }
    state.gpr[31] = rotation;
    for (unsigned i = 0; i < 64u; ++i) {
        VERIFY((rotation._u32[0] & 15u) == mask193(pattern, mask_index, n, i));
        rotation = spu_rotqbii(rotation, 4);
    }

    uint32_t optional = 0x24000u;
    for (unsigned it = 0; it < n; ++it) {
        const unsigned bits = mask193(pattern, mask_index, n, it);
        for (unsigned lane = 0; lane < 4u; ++lane) {
            const uint32_t offset = (it * 4u + lane) * 16u;
            store193(0x20000u + it * 16u + lane * 4u, offset);
            uint32_t mandatory = 0x3e000000u + (it + lane) * 0x8000u;
            if (data == SMALL193) mandatory = 0x3f000000u;
            if (data == NEAR_MAX193) mandatory = it == 0u ? 0x3f800000u : 0u;
            if (data == OVERFLOW193) mandatory = 0x40000000u;
            store193(0x22000u + it * 16u + lane * 4u, mandatory);
            for (unsigned component = 0; component < 4u; ++component) {
                const uint32_t sign = ((it + lane + component) & 1u) << 31;
                uint32_t coord = sign | (0x3f000000u + (it * 19u + lane * 4u + component) * 0x400u);
                if (data == SMALL193) coord = small_values[(it + lane * 4u + component) % 10u];
                if (data == NEAR_MAX193) coord = sign | 0x7f7ffffeu;
                if (data == OVERFLOW193) coord = sign | 0x7f000000u;
                if (data == EXTENDED_LAST193 && it + 1u == n) coord = sign | 0x7f800001u;
                store193(0x28000u + offset + component * 4u, coord);
            }
        }
        for (unsigned group = 0; group < 4u; ++group) {
            if (!(bits & (8u >> group))) continue;
            for (unsigned lane = 0; lane < 4u; ++lane) {
                uint32_t weight = 0x3e000000u + (it * 17u + group * 4u + lane) * 0x100u;
                if (data == SMALL193) weight = (lane & 1u) ? 0x80000000u : 0x3f000000u;
                if (data == NEAR_MAX193) weight = 0u;
                store193(optional + lane * 4u, weight);
            }
            optional += 16u;
        }
    }
    if (data == EXTENDED_ACC193) state.gpr[74]._u32[0] = 0x7f800001u;
}

static void compare193(unsigned n, unsigned pattern, unsigned mask_index, unsigned data)
{
    seed193(n, pattern, mask_index, data);
    copy_state(&a);
    trace_ctx = &a;
    configure(1, 0);
    continuation0be38 = 0;
    g_spu_trampoline_fn = NULL;
    jobmod_9039b3cc346b_e0030_spu_func_0000BE38(&a);
    const unsigned continuations = continuation0be38;
    const unsigned fp = _mm_getcsr();
    void (*const trampoline)(spu_context*) = g_spu_trampoline_fn;

    copy_state(&b);
    trace_ctx = &b;
    configure(1, 0);
    const int taken = gt6_native_smoothmesh_0BE38(&b);
    VERIFY(taken == (data < OVERFLOW193));
    if (!taken) {
        b.ls = state.ls;
        VERIFY(!memcmp(&b, &state, sizeof b));
    }

    copy_state(&b);
    trace_ctx = &b;
    configure(1, 0);
    continuation0be38 = 0;
    g_spu_trampoline_fn = NULL;
    installed_0BE38(&b);
    VERIFY(continuation0be38 == continuations);
    VERIFY(_mm_getcsr() == fp && g_spu_trampoline_fn == trampoline);
    VERIFY(!memcmp(a.ls, b.ls, SPU_LS_SIZE));
    a.ls = b.ls = NULL;
    VERIFY(!memcmp(&a, &b, sizeof a));
}

int main(int argc, char** argv)
{
    const int result = be38_0192_main(argc, argv);
    if (result || argc != 1) return result;
    const unsigned csr = _mm_getcsr();
    selectors193();
    static const unsigned ns[] = {4, 5, 31, 32, 33, 63, 64};
    trial = 0;
    for (unsigned i = 0; i < sizeof(ns) / sizeof(ns[0]); ++i)
        for (unsigned pattern = 0; pattern < PATTERNS193; ++pattern)
            for (unsigned mask_index = 0; mask_index < sizeof(masks193) / sizeof(masks193[0]); ++mask_index)
                for (unsigned data = 0; data < DATA_CASES193; ++data) {
                    compare193(ns[i], pattern, mask_index, data);
                    ++trial;
                }
    _mm_setcsr(csr);
    printf("BE38_0193 cases=%u mismatches=0\n", trial);
    return 0;
}
