/* A disposable address space and the two isolated lifted insertion routines.
 * Preserve real guest load semantics and compare all visible CPU state,
 * every issued load and the context observed at the CAS/ready boundaries. */
#include <windows.h>
#include <atomic>
#include <initializer_list>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <thread>
#include "ppu_recomp.h"

#undef vm_read32
#undef vm_read64
#undef vm_write64
#define REQUIRE203(c) do { if (!(c)) { std::fprintf(stderr,"FAIL line %d %s\n",__LINE__,#c); std::abort(); } } while (0)
namespace {
constexpr unsigned capacity203=0x40000, head203=0x12000, rows203=0x18000, shifted203=0x20000;
alignas(128) unsigned char arena203[capacity203];
unsigned char mirror203[capacity203];
using Run203 = void (*)(ppu_context*);
struct Trace203 {
    uint64_t hash=0xcbf29ce484222325ULL;
    unsigned heads=0, slots=0, cas=0, ready=0, slow=0, probes=0, found=0;
};
thread_local Trace203 trace203;
thread_local ppu_context* current203;
thread_local unsigned style203, tries203;
thread_local bool race203;
uint32_t actual_head203;

void put32(unsigned a,uint32_t x) {
    x=_byteswap_ulong(x); std::memcpy(arena203+a,&x,4);
}
void put64(unsigned a,uint64_t x) {
    x=_byteswap_uint64(x); std::memcpy(arena203+a,&x,8);
}
uint64_t read64(unsigned a) {
    uint64_t x; std::memcpy(&x,arena203+a,8); return _byteswap_uint64(x);
}
#ifdef OBSERVE203
void mark203(uint64_t x) { trace203.hash=(trace203.hash ^ x)*1099511628211ULL; }
void inspect203() {
    const auto& c=*current203;
    for (auto v:c.gpr) mark203(v);
    mark203(c.lr); mark203(c.cr); mark203(c.reserve_addr); mark203(c.reserve_value);
}
uint32_t rd32_203(const ppu_mm* m,uint64_t ea) {
    if ((uint32_t)ea==actual_head203) {
        ++trace203.heads;
        if (style203==2 && trace203.heads==4u) put32(actual_head203,shifted203);
        if (style203==3 && trace203.heads==4u) put32(actual_head203,shifted203+1);
    }
    const auto r=vm_read32_mm(m,ea); mark203(ea); mark203(r); return r;
}
uint64_t rd64_203(const ppu_mm* m,uint64_t ea) {
    if (ea<0x30000u) ++trace203.slots;
    const auto r=vm_read64_mm(m,ea); mark203(ea); mark203(r); return r;
}
#define vm_read32_mm(m,x) rd32_203(m,x)
#define vm_read64_mm(m,x) rd64_203(m,x)
#endif
}
uint8_t* vm_base=arena203;
int vm_inline_ok=1,vm_inline_st_ok=1;
uint32_t ppu_vm_size=capacity203, ppu_hle_inject_base=0x10000u;
uint32_t g_barrier_sync_watch=0,g_null_sweep_hi=0;
const unsigned char* g_spu_coh_bits=nullptr;
uint32_t vm_read32(uint64_t addr) {
    const uint32_t a=(uint32_t)addr;
    REQUIRE203(a<=capacity203-4u);
    ++trace203.slow;
#ifdef OBSERVE203
    inspect203();
#endif
    uint32_t v;
    std::memcpy(&v,arena203+a,4); return _byteswap_ulong(v);
}
uint64_t vm_read64(uint64_t addr) {
    const uint32_t a=(uint32_t)addr;
    REQUIRE203(a<=capacity203-8u);
    ++trace203.slow;
#ifdef OBSERVE203
    inspect203();
#endif
    return read64(a);
}
void vm_write64(uint64_t addr,uint64_t value) {
    REQUIRE203((uint32_t)addr<=capacity203-8u); put64((uint32_t)addr,value);
}
int ppu_stdcx64(uint64_t ea,uint64_t old,uint64_t value) {
    REQUIRE203(!old && ea<=capacity203-8u);
    ++trace203.cas;
#ifdef OBSERVE203
    inspect203(); mark203(ea); mark203(value);
#endif
    if (tries203) {
        --tries203;
        if (style203==5) put64((uint32_t)ea,0xdeadbeef);
        return 0;
    }
    if (ea&7u) {
        REQUIRE203(!race203);
        if (read64((unsigned)ea)!=old) return 0;
        put64((unsigned)ea,value); return 1;
    }
    uint64_t expected=0;
    return __atomic_compare_exchange_n(reinterpret_cast<uint64_t*>(arena203+ea),&expected,
                                      _byteswap_uint64(value),false,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST);
}
void func_00B318F4(ppu_context* c) {
    REQUIRE203(c==current203 && c->lr==0x00B32A0Cu);
    ++trace203.ready;
#ifdef OBSERVE203
    inspect203();
#endif
    c->gpr[3]=0xdead;
}
#define DRAIN_TRAMPOLINE(c) ((void)(c))
#include "gt6_request_0203.h"
#ifdef OBSERVE203
static int observed_scan203(ppu_context* ctx,const ppu_mm& mm) {
    ++trace203.probes;
    const int result=gt6_req_scan203(ctx,mm);
    trace203.found+=result==GT6_REQ_CLAIM203;
    return result;
}
#define gt6_req_scan203(c,m) observed_scan203(c,m)
#endif
#include "pins203.inc"

static ppu_context seed203(unsigned index,uint64_t tag,uint64_t lr,unsigned id=0)
{
    ppu_context c{};
    c.gpr[1]=0x34000+id*0x200u; c.gpr[3]=actual_head203;
    c.gpr[4]=tag; c.gpr[5]=index; c.gpr[31]=0xf1356890aULL;
    c.xer=(index&1u)<<31; c.cr=0x893abcde; c.lr=lr;
    c.reserve_addr=12; c.reserve_value=123; c.reserve_valid=1;
    return c;
}

static Trace203 sample203(Run203 run,unsigned style,unsigned depth,unsigned start,ppu_context& r)
{
    std::memset(arena203,0,capacity203);
    actual_head203=style==6?head203+1u:head203;
    ppu_hle_inject_base=style==7 ? actual_head203-0x2008u : 0u;
    vm_inline_ok=(style!=8);
    ppu_vm_size=style==9?rows203+40u:capacity203;
    const unsigned base=style==10?rows203+3u:rows203;
    put32(actual_head203,base);
    put32(actual_head203+8,(depth&1u)?0x1a00u:0u);
    put32(actual_head203+12,0x66);
    for (unsigned i=0;i<depth;++i) {
        const uint64_t tag=(i&1u)?0xf000000000000010ULL+i:i+3;
        put64(base+(i+start)*8u,tag);
        put64(shifted203+(style==3)+(i+start)*8u,tag^1234u);
    }
    r=seed203(start,0x0011223344556677ULL,
              style==11?0xdeadbeefu:(depth&1u)?0x8eb19cu:0xc2b498u);
    style203=style;
    tries203=style==4?2u:style==5?1u:0u;
    current203=&r; trace203={};
    run(&r);
    REQUIRE203(r.gpr[3]==start+depth+1u+(style==5) && !r.reserve_addr);
    REQUIRE203(trace203.ready==(depth&1u) && trace203.cas==1u+(style==4?2u:style==5?1u:0u));
    return trace203;
}

static int check203()
{
    unsigned cases=0, hits=0, probes=0, loads=0;
    for (unsigned style=0;style<12;++style) {
        for (unsigned depth: {0u,1u,2u,3u,4u,5u,7u,16u,31u,63u,128u,511u}) {
            for (unsigned start: {0u,1u,15u}) {
                ppu_context a{},b{};
                const auto x=sample203(old203,style,depth,start,a);
                std::memcpy(mirror203,arena203,capacity203);
                const auto y=sample203(new203,style,depth,start,b);
                REQUIRE203(!std::memcmp(mirror203,arena203,capacity203));
                REQUIRE203(!std::memcmp(&a,&b,sizeof(a)));
                REQUIRE203(x.hash==y.hash && x.slow==y.slow && x.heads==y.heads && x.slots==y.slots);
                if (style>=6u && style!=9u) REQUIRE203(!y.found);
                hits+=y.found; probes+=y.probes; loads+=y.slots;
                ++cases;
            }
        }
    }
    std::printf("REQUEST203 CASES=%u CALLS=%u CLAIMS=%u SLOT_LOADS=%u ORDER_DIFFS=0 REG_DIFFS=0 VM_DIFFS=0\n",
                cases,probes,hits,loads);
#ifdef OBSERVE203
    REQUIRE203(probes && (!!hits==!!gt6_req_enabled203()));
    return hits ? 0 : 3;
#else
    return 0;
#endif
}

static int race_check203()
{
    constexpr unsigned workers=4, groups=192, per=64, total=workers*per;
    actual_head203=head203; put32(head203,rows203);
    std::atomic<unsigned> start{0}, ready{0}, done{0};
    std::thread th[workers];
    for (unsigned id=0;id<workers;++id) th[id]=std::thread([&,id] {
        race203=true;
        ++ready;
        for (unsigned batch=1;batch<=groups;++batch) {
            while (start.load(std::memory_order_acquire)<batch) std::this_thread::yield();
            for (unsigned i=0;i<per;++i) {
                auto c=seed203(0,1u+id*per+i,0x8eb19cu,id);
                current203=&c;
                new203(&c);
                REQUIRE203(c.gpr[3]>=1u && c.gpr[3]<=total);
            }
            done.fetch_add(1,std::memory_order_acq_rel);
        }
    });
    while (ready.load()!=workers) std::this_thread::yield();
    for (unsigned batch=1;batch<=groups;++batch) {
        std::memset(arena203+rows203,0,total*8u);
        start.store(batch,std::memory_order_release);
        while (done.load(std::memory_order_acquire)!=batch*workers) std::this_thread::yield();
        bool seen[total+1]={};
        for (unsigned j=0;j<total;++j) {
            const auto value=read64(rows203+j*8u);
            REQUIRE203(value && value<=total && !seen[value]);
            seen[value]=true;
        }
    }
    for (auto& t:th) t.join();
    std::printf("REQUEST_RACE203 WRITERS=%u ACCEPTED=%u LOST=0 DUP=0 TORN=0\n",workers,groups*total);
    return 0;
}

static int bench203()
{
    // No address hints. A free head, short walks and dense lists are all
    // represented. This is a synthetic workload, not a measured histogram.
    constexpr unsigned depths[]={0,1,3,7,15,31,63,127};
    constexpr unsigned rounds=8192;
    const ULONGLONG end=GetTickCount64()+25000u;
    actual_head203=head203;
    put32(head203,rows203);
    for (unsigned pair=0;pair<4;++pair) {
        uint64_t sums[2]={}, slots[2]={}, claims[2]={}, work[2]={}, groups=0;
        for (unsigned k=0;k<8u;++k) {
            const unsigned d=depths[k];
            // Derived reservation state transitions in the lifted source.
            groups+=uint64_t(1u+(d!=0u))*rounds;
            for (unsigned i=0;i<d;++i) put64(rows203+i*8u,0x100+i);
            uint64_t trials[2]={};
            for (unsigned pass=0;pass<2;++pass) {
                const unsigned arm=pass^(pair&1u);
                const Run203 run=arm ? new203 : old203;
                auto ctx=seed203(0,0x12345678u,0x8eb19cu);
                current203=&ctx;
                trace203={};
                ULONG64 a=0,b=0;
                REQUIRE203(QueryThreadCycleTime(GetCurrentThread(),&a));
                for (unsigned i=0;i<rounds;++i) {
                    put64(rows203+8u*d,0);
                    ctx.gpr[3]=head203;
                    ctx.gpr[5]=0;
                    run(&ctx);
                    work[arm]+=ctx.gpr[3];
                }
                REQUIRE203(QueryThreadCycleTime(GetCurrentThread(),&b) && b>a);
                REQUIRE203(GetTickCount64()<end && trace203.cas==rounds);
                REQUIRE203(read64(rows203+8u*d)==0x12345678u);
                claims[arm]+=trace203.cas;
                slots[arm]+=uint64_t(d+1u)*rounds;
                trials[arm]=b-a; sums[arm]+=trials[arm];
            }
            std::printf("DEPTH=%u PAIR=%u A_CYCLES=%llu B_CYCLES=%llu N=%u\n",d,pair,trials[0],trials[1],rounds);
        }
        REQUIRE203(work[0]==work[1] && slots[0]==work[0] && slots[1]==work[1]);
        std::printf("PAIR=%u ORDER=%s A_CYCLES=%llu B_CYCLES=%llu CALLS=%u PROBES=%llu "
                    "A_CAS=%llu B_CAS=%llu A_REG_SETS=%llu B_REG_SETS=%llu\n",
                    pair,pair&1u?"BA":"AB",sums[0],sums[1],8u*rounds,slots[0],claims[0],
                    claims[1],slots[0],groups);
    }
    return 0;
}

int main(int argc,char** argv)
{
    if (argc!=2) return 2;
    if (!std::strcmp(argv[1],"--check")) return check203();
    if (!std::strcmp(argv[1],"--race")) return race_check203();
    if (!std::strcmp(argv[1],"--bench")) return bench203();
    return 2;
}
