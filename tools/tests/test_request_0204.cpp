/* Real 0203 insertion and 057 ready count, with bounded fixture memory. */
#ifdef OBSERVE203
static void read_observe204();
#endif
#include "request_env204.inc"

namespace {
constexpr unsigned desc204=0x1a000u, ready204=0x24000u;
thread_local unsigned retries204, cas204, reads204, inline204;
thread_local bool raise204;

#ifdef OBSERVE203
void read_observe_inner204()
{
    if (current203 && current203->lr==0x00B32A0Cu) {
        ++reads204;
        inspect203();
    }
}
#endif

void drain204(ppu_context* ctx)
{
    REQUIRE203(ctx==current203 && ctx->lr==0x00B32A0Cu);
    ++trace203.ready;
#ifdef OBSERVE203
    inspect203();
#endif
}
}

#ifdef OBSERVE203
static void read_observe204() { read_observe_inner204(); }
#endif

int ppu_stwcx32(uint64_t ea,uint32_t expected,uint32_t value)
{
    REQUIRE203((ea&3u)==0 && ea<=capacity203-4u);
    ++cas204;
#ifdef OBSERVE203
    inspect203(); mark203(ea); mark203(expected); mark203(value);
#endif
    if (retries204) {
        --retries204;
        if (raise204) put32((unsigned)ea,0xffff0011u);
        return 0;
    }
    uint32_t wire=_byteswap_ulong(expected);
    return __atomic_compare_exchange_n(reinterpret_cast<uint32_t*>(arena203+ea),&wire,
        _byteswap_ulong(value),false,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST);
}

#define DRAIN_TRAMPOLINE(c) drain204(c)
#include "gt6_request_0203.h"
#include "pins204.inc"

static ppu_context seed204(unsigned start,uint64_t lr,unsigned worker=0)
{
    ppu_context ctx{};
    for (unsigned i=0;i<32u;++i) ctx.gpr[i]=UINT64_C(0xf235034567800000)|i;
    ctx.gpr[1]=0x34000u+worker*0x200u;
    ctx.gpr[3]=head203;
    ctx.gpr[4]=0x1020304050607070ULL+worker;
    ctx.gpr[5]=start;
    ctx.cr=0x893abcde;
    ctx.xer=(start&1u)<<31;
    ctx.lr=lr;
    ctx.reserve_addr=12u;
    ctx.reserve_value=123u;
    ctx.reserve_valid=1;
    return ctx;
}

static void setup204(unsigned start,unsigned depth,unsigned style)
{
    actual_head203=head203;
    vm_inline_ok=style!=7u;
    ppu_vm_size=style==9u ? ready204 : capacity203;
    ppu_hle_inject_base=style==8u ? ready204-0x2008u : 0u;
    std::memset(arena203,0,sizeof arena203);
    put32(head203,rows203);
    put32(head203+8u,style==0u ? 0u : desc204);
    const unsigned workload=style==6u ? 0x1fffe003u : (style==9u ? 0u : 3u);
    const uint32_t offset=(workload<<4)+0x40u;
    put32(head203+12u,workload);
    put32(desc204,ready204-offset);
    const unsigned target=start+depth+1u;
    unsigned count=0;
    if (style==2u || style==8u) count=target-1u;
    if (style==3u) count=target;
    if (style==4u) count=target+1u;
    put32(ready204,(count<<16)|0x8a31u);
    for (unsigned i=0;i<depth;++i) put64(rows203+(start+i)*8u,UINT64_C(0xc123456789000000)+i);
    trace203={};
    style203=tries203=0;
    retries204=(style==2u || style==5u) ? 2u : 0u;
    raise204=style==5u;
    cas204=reads204=inline204=0u;
}

static int check204()
{
    unsigned cases=0, drains=0, sc=0, loads=0, inlined=0;
    for (unsigned style=0;style<10u;++style)
        for (unsigned depth: {0u,1u,2u,7u,31u,127u})
            for (unsigned start: {0u,1u,15u})
                for (uint64_t lr: {UINT64_C(0x008eb19c),UINT64_C(0x00c2b498)}) {
                    ppu_context a=seed204(start,lr), b=a;
                    setup204(start,depth,style);
                    current203=&a;
                    old204(&a);
                    std::memcpy(mirror203,arena203,sizeof arena203);
                    const auto x=trace203;
                    const unsigned scs=cas204, observed=reads204;
                    setup204(start,depth,style);
                    current203=&b;
                    new204(&b);
                    REQUIRE203(!std::memcmp(&a,&b,sizeof a) && !std::memcmp(mirror203,arena203,sizeof arena203));
                    REQUIRE203(x.hash==trace203.hash && x.ready==trace203.ready && x.slow==trace203.slow &&
                               x.heads==trace203.heads && x.slots==trace203.slots && x.cas==trace203.cas);
                    REQUIRE203(scs==cas204 && observed==reads204 && b.lr==lr && b.gpr[3]==start+depth+1u);
                    REQUIRE203(trace203.ready==(style!=0u) && b.gpr[2]==a.gpr[2]);
                    REQUIRE203(cas204==(style==0u || style==3u || style==4u ? 0u :
                        style==2u ? 3u : style==5u ? 1u : 1u));
                    ++cases; drains+=trace203.ready; sc+=cas204; loads+=reads204; inlined+=inline204;
                }
#ifdef OBSERVE203
    REQUIRE203(inlined==(gt6_req_ready_enabled204() ? drains : 0u));
#endif
    std::printf("REQUEST_0204 CHECK=%u DRAIN=%u SC=%u READY_READS=%u INLINE=%u STATE_DIFF=0 VM_DIFF=0\n",
                cases,drains,sc,loads,inlined);
    return gt6_req_ready_enabled204() ? 0 : 3;
}

static void race_arm204(Run203 run)
{
    constexpr unsigned workers=4u, each=32u, total=workers*each, groups=24u;
    actual_head203=head203;
    vm_inline_ok=1;
    ppu_vm_size=capacity203;
    ppu_hle_inject_base=0;
    put32(head203,rows203);
    put32(head203+8u,desc204);
    put32(head203+12u,0u);
    put32(desc204,ready204-0x40u);
    std::atomic<unsigned> step{0}, done{0};
    std::thread threads[workers];
    for (unsigned id=0;id<workers;++id) threads[id]=std::thread([&,id] {
        race203=true;
        for (unsigned group=1;group<=groups;++group) {
            while (step.load(std::memory_order_acquire)<group) std::this_thread::yield();
            for (unsigned i=0;i<each;++i) {
                auto ctx=seed204(0,id&1u ? 0x008eb19cu : 0x00c2b498u,id);
                ctx.gpr[4]=id*each+i+1u;
                current203=&ctx;
                run(&ctx);
                REQUIRE203(ctx.gpr[3]>=1u && ctx.gpr[3]<=total);
            }
            done.fetch_add(1,std::memory_order_acq_rel);
        }
    });
    for (unsigned group=1;group<=groups;++group) {
        std::memset(arena203+rows203,0,total*8u);
        put32(ready204,0x8a31u);
        step.store(group,std::memory_order_release);
        while (done.load(std::memory_order_acquire)!=group*workers) std::this_thread::yield();
        bool seen[total+1]{};
        for (unsigned i=0;i<total;++i) {
            const auto tag=read64(rows203+i*8u);
            REQUIRE203(tag && tag<=total && !seen[tag]);
            seen[tag]=true;
        }
        uint32_t word;
        std::memcpy(&word,arena203+ready204,sizeof word);
        REQUIRE203(_byteswap_ulong(word)==((total<<16)|0x8a31u));
    }
    for (auto& t:threads) t.join();
}

static int bench204()
{
    constexpr unsigned iterations=32768u;
    const ULONGLONG limit=GetTickCount64()+25000u;
    for (unsigned pair=0;pair<4u;++pair) {
        uint64_t cycles[2]{}, drains[2]{}, scs[2]{}, hashes[2]{};
        for (unsigned turn=0;turn<2u;++turn) {
            const unsigned arm=turn^(pair&1u);
            const Run203 run=arm ? new204 : old204;
            setup204(0,0,1);
            auto ctx=seed204(0,0x008eb19cu);
            current203=&ctx;
            ULONG64 begin,end;
            REQUIRE203(QueryThreadCycleTime(GetCurrentThread(),&begin));
            for (unsigned i=0;i<iterations;++i) {
                put64(rows203,0);
                put32(ready204,(i&3u)<<16);
                ctx.gpr[3]=head203;
                ctx.gpr[5]=0u;
                ctx.gpr[4]=0x12345678u;
                ctx.lr=i&1u ? 0x008eb19cu : 0x00c2b498u;
                run(&ctx);
                hashes[arm]+=ctx.cr+ctx.reserve_value+ctx.gpr[3]+ctx.gpr[4]+ctx.gpr[9];
            }
            REQUIRE203(QueryThreadCycleTime(GetCurrentThread(),&end) && end>begin);
            REQUIRE203(GetTickCount64()<limit && trace203.ready==iterations && trace203.cas==iterations);
            cycles[arm]=end-begin; drains[arm]=trace203.ready; scs[arm]=cas204;
        }
        REQUIRE203(hashes[0]==hashes[1] && scs[0]==scs[1]);
        std::printf("PAIR=%u ORDER=%s A_CYCLES=%llu B_CYCLES=%llu CALLS=%u "
                    "A_DRAIN=%llu B_DRAIN=%llu A_SC=%llu B_SC=%llu EXACT=1\n",
                    pair,pair&1u?"BA":"AB",cycles[0],cycles[1],iterations,drains[0],drains[1],scs[0],scs[1]);
    }
    return 0;
}

int main(int argc,char** argv)
{
    if (argc!=2) return 2;
    if (!std::strcmp(argv[1],"--check")) return check204();
    if (!std::strcmp(argv[1],"--race")) {
        race_arm204(old204); race_arm204(new204);
        std::puts("REQUEST_RACE_0204 ARMS=2 ACCEPTED_PER_ARM=3072 LOST=0 DUP=0 TORN=0 READY=EXACT");
        return 0;
    }
    if (!std::strcmp(argv[1],"--bench") && gt6_req_ready_enabled204()) return bench204();
    return 2;
}
