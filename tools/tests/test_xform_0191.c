/* Differential test of the native transform at the staged owner's consumer. */
#define main original_upper188_main
#include "test_upper_0188.c"
#undef main
#define WIN32_LEAN_AND_MEAN
#define NOUSER
#include <windows.h>

static uint32_t xseed191 = 1u;
static uint32_t next191(void)
{
    xseed191 = xseed191 * 1664525u + 1013904223u;
    return xseed191;
}
static void compare191(uint32_t n, int pack, unsigned kind)
{
    static const uint32_t special[] = {
        0, 0x80000000u, 1, 0x80000001u, 0x007fffffu, 0x00800000u, 0x80800000u,
        0x3f000000u, 0xbf000000u, 0x3f800000u, 0xbf800000u,
        0x7f7ffffeu, 0x7f7fffffu, 0xff7fffffu, 0x7fc00000u, 0x7f800000u
    };
    upper188_seed(&owner, actual, n);
    upper188_enter_leaf(&owner);
    if (kind & 1u) owner.gpr[0] = spu_link(0x8888u);
    sm_clip188 = pack;
    for (uint32_t v = 0; v < n; ++v) {
        for (uint32_t j = 0; j < 4; ++j) {
            const uint32_t r = next191();
            uint32_t bits = (r & 0x807fffffu) | ((120u + ((r >> 24) & 15u)) << 23);
            if (kind < 2) bits = (r & 0x80000000u) | ((r >> 25) & 1u);
            if (kind == 2 || (kind == 3 && (v % 13u) == 1u)) bits = special[(r >> 17) & 15u];
            sm_write_be32(actual + UPPER188_IN + v*UPPER188_STRIDE + 4u*j, bits);
        }
    }
    if (kind < 2) {
        for (unsigned i=0; i<16; ++i)
            sm_write_be32(actual+UPPER188_MAT+4u*i, (next191() & 0x80000000u));
    }
    if (kind >= 4) {
        for (unsigned i=0; i<16; ++i)
            sm_write_be32(actual+UPPER188_MAT+4u*i, (next191() & 0x807fffffu) | 0x3f000000u);
    }
    if (kind & 1u) owner.gpr[7] = spu_splat_u32(0xbf800000u);
    foreign = owner;
    foreign.ls = expected;
    memcpy(expected, actual, sizeof(actual));
    const unsigned start = _mm_getcsr();
    sm_zero191=0;
    CHECK(gt6_native_smoothmesh_14480(&owner));
    const unsigned result = _mm_getcsr();
    _mm_setcsr(start);
    sm_zero191=1;
    CHECK(gt6_native_smoothmesh_14480(&foreign));
    CHECK(result == _mm_getcsr() && !memcmp(expected,actual,sizeof(actual)) &&
          !memcmp(owner.gpr,foreign.gpr,sizeof(owner.gpr)));
    ++cases;
}
static void measure191(int arm, uint32_t n)
{
    enum { R = 32768 };
    upper188_seed(&owner,actual,n);
    upper188_enter_leaf(&owner);
    sm_zero191=arm;
    ULONG64 a,b;
    CHECK(QueryThreadCycleTime(GetCurrentThread(), &a));
    for (unsigned i=0;i<R;++i) {
        sm_write_be32(actual+UPPER188_IN,0x3e801000u+i);
        CHECK(gt6_native_smoothmesh_14480(&owner));
    }
    CHECK(QueryThreadCycleTime(GetCurrentThread(), &b));
    uint32_t h=1;
    for (uint32_t i=0;i<n*16;++i)
        h=h*16777619u ^ actual[UPPER188_OUT+i];
    printf("XFORM191 ARM=%d PACK=%d N=%u CALLS=%u C=%llu HASH=%u\n",arm,sm_clip188,n,R,b-a,h);
}
int main(int argc,char** argv)
{
    sm_mode=1;
    g_spu_ls_rdiag=g_spu_ls_wdiag=0;
    if (argc==2 && !strcmp(argv[1],"bench")) {
        for (int k=0; k<=1; ++k) {
            sm_clip188=k;
            for (unsigned n=65;n<=257;n+=64)
                for (unsigned i=0; i<4; ++i) measure191(i==1 || i==2,n);
        }
        return 0;
    }
    for (unsigned n=3;n<=260;n+=1)
        for (int k=0;k<=1;++k)
            for (unsigned kind=0;kind<6;++kind) compare191(n,k,kind);
    printf("XFORM191 CASES=%u GPR_DIFFS=0 LS_DIFFS=0 MXCSR_DIFFS=0\n",cases);
    return 0;
}
