// Standalone queue fixture. Generated includes contain the three unmodified
// stage outputs and the existing memory, register and notification probes.
#define main entry204
#include "ready208.inc"
#undef main
#include "walk208.inc"

static int compare208()
{
    unsigned cases=0,reads=0,claims=0;
    for (unsigned k=0;k<2u;++k) {
        caller207=k ? 0x00c2b498u : 0x008eb19cu;
        for (unsigned style=0;style<12;++style)
            for (unsigned depth : {0u,1u,2u,3u,4u,5u,7u,16u,31u,63u,128u,511u})
                for (unsigned start : {0u,1u,15u}) {
                    ppu_context a{},b{};
                    auto x=sample203(new204,style,depth,start,a);
                    std::memcpy(mirror203,arena203,capacity203);
#ifdef OBSERVE203
                    const auto count=free208+occupied208;
#endif
                    const auto y=sample203(func_00B32998,style,depth,start,b);
                    REQUIRE203(!std::memcmp(mirror203,arena203,capacity203));
                    REQUIRE203(!std::memcmp(&a,&b,sizeof a));
                    REQUIRE203(x.hash==y.hash && x.slow==y.slow && x.heads==y.heads &&
                               x.slots==y.slots && x.ready==y.ready && x.cas==y.cas);
#ifdef OBSERVE203
                    if (start || k || style==11u) REQUIRE203(count==free208+occupied208);
#endif
                    claims+=y.cas; reads+=y.slots; ++cases;
                }
    }
#ifdef OBSERVE203
    std::printf("HEAD208 CASES=%u FREE=%u OCCUPIED=%u READS=%u CAS=%u VM_DIFF=0 REG_DIFF=0 ORDER_DIFF=0\n",
        cases,free208,occupied208,reads,claims);
    REQUIRE203((free208!=0u && occupied208!=0u)==(gt6_head_mode208!=0));
    return free208 ? 0 : 3;
#else
    std::printf("HEAD208 CASES=%u READS=%u CAS=%u VM_DIFF=0 REG_DIFF=0\n",cases,reads,claims);
    return 0;
#endif
}

static int receipts208()
{
    using namespace gt6_post208;
    constexpr uint32_t job=0x44556677u;
    REQUIRE203(active() && (gt6_head_mode208==2 || !gt6_head_mode208));
    caller207=0x008eb19cu;
    for (unsigned style : {0u,4u,5u}) {
        ppu_context c{};
        const auto now=gt6_request206::stamp();
        begin(&c,job,job+4,now);
        REQUIRE203(!associate(job+4,2,3,now));
        const auto id=associate(job,2,3,now);
        REQUIRE203(id && associate(job+4,2,3,now)==id && !associate(job+4,3,3,now));
        const auto t=sample203(func_00B32998,style,0,0,c);
        const auto end=gt6_request206::stamp();
        const auto got=get(id,2,3,now,end);
        REQUIRE203(got.key.serial==id && got.advanced==c.gpr[3] && got.retries==t.cas-1u);
        REQUIRE203(now<=got.enter && got.enter<=got.before && got.before<=got.post && got.post<=end);
        REQUIRE203(!take(&c,job).serial && !get(id,2,3,now,got.post-1u).key.serial);
        REQUIRE203(!get(id,3,3,now,end).key.serial && !get(id,2,4,now,end).key.serial);
        REQUIRE203(!get(id,2,3,now+1,end).key.serial);
        auto& slot=records[id%capacity];
        REQUIRE203(!slot.busy.test_and_set());
        REQUIRE203(!get(id,2,3,now,end).key.serial);
        slot.busy.clear();
        put({id+capacity,2,3,now},now,now,now,1,0);
        put(got.key,now,now,now,1,0);
        REQUIRE203(!get(id,2,3,now,end).key.serial);
        begin(&c,job,0,now); REQUIRE203(associate(job,2,3,now) && !take(&c,job+4).serial);
        begin(&c,job,0,now); REQUIRE203(associate(job,2,3,now) && !take(&t,job).serial);
    }
#ifdef OBSERVE203
    REQUIRE203((free208!=0)==(gt6_head_mode208!=0));
#endif
    std::puts("RECEIPT208 POST_ORDER=3 STALE=0 CONTENDED=UNKNOWN OVERWRITTEN=UNKNOWN");
    return 0;
}

// Keep the same descriptor addresses across eight full table rotations.
// The reader must never accept an old serial, even at identical QPC ticks.
static int rollover208()
{
    using namespace gt6_post208;
    constexpr unsigned writers=4, per=capacity/writers;
    Token latest[capacity]{}, prior[capacity]{};
    REQUIRE203(active());
    for (unsigned wave=0;wave<8u;++wave) {
        std::thread worker[writers];
        for (unsigned w=0;w<writers;++w) worker[w]=std::thread([&,w] {
            const uint32_t descriptor=0x10000u+16u*w;
            for (unsigned k=0;k<per;++k) {
                const unsigned index=w*per+k;
                const uint64_t job=1u+index;
                begin(&latest[index],descriptor,0,100);
                REQUIRE203(associate(descriptor,7,job,100));
                auto token=take(&latest[index],descriptor);
                REQUIRE203(token.serial && token.submit==job);
                put(token,101,102,103,job,wave);
                latest[index]=token;
            }
        });
        for (auto& t:worker) t.join();
        for (unsigned k=0;k<capacity;++k) {
            const auto r=get(latest[k].serial,7,k+1u,100,104);
            REQUIRE203(r.key.serial && r.advanced==k+1u && r.retries==wave);
            if (wave) REQUIRE203(!get(prior[k].serial,7,k+1u,100,104).key.serial);
            prior[k]=latest[k];
        }
    }
    std::puts("ROLLOVER208 WRITERS=4 ACCEPTED=16384 EXPIRED=14336 STALE=0 TORN=0");
    return 0;
}

static int cycles208()
{
    constexpr unsigned order[][3]={{0,1,2},{2,1,0},{1,2,0},{0,2,1},{2,0,1},{1,0,2}};
    const Run203 arms[]={old204,new204,func_00B32998};
    const ULONGLONG end=GetTickCount64()+25000u;
    actual_head203=head203; put32(head203,rows203);
    REQUIRE203(gt6_head_mode208==1u);
    for (unsigned pair=0;pair<6;++pair) {
        for (unsigned depth : {0u,1u,3u,7u,15u,31u,63u,127u}) {
            const unsigned rounds=depth<4 ? 65536u : 16384u;
            for (unsigned i=0;i<depth;++i) put64(rows203+i*8u,0x100+i);
            uint64_t cycles[3]={};
            for (unsigned arm : order[pair]) {
                auto ctx=seed203(0,0x12345678u,0x8eb19cu);
                const auto run=arms[arm];
                current203=&ctx;
                trace203={};
                uint64_t work=0;
                ULONG64 a=0,b=0;
                REQUIRE203(QueryThreadCycleTime(GetCurrentThread(),&a));
                for (unsigned i=0;i<rounds;++i) {
                    put64(rows203+8u*depth,0);
                    ctx.gpr[3]=head203; ctx.gpr[5]=0;
                    run(&ctx); work+=ctx.gpr[3];
                }
                REQUIRE203(QueryThreadCycleTime(GetCurrentThread(),&b) && b>a);
                REQUIRE203(GetTickCount64()<end && trace203.cas==rounds);
                REQUIRE203(work==uint64_t(depth+1)*rounds && read64(rows203+8u*depth)==0x12345678u);
                cycles[arm]=b-a;
            }
            std::printf("DEPTH=%u PAIR=%u C206=%llu C207=%llu C208=%llu CAS=%u SLOTS=%u\n",
                depth,pair,cycles[0],cycles[1],cycles[2],rounds,(depth+1u)*rounds);
        }
    }
    return 0;
}

int main(int argc,char** argv)
{
    if (argc!=2) return 2;
    if (!std::strcmp(argv[1],"--walk")) return compare208();
    if (!std::strcmp(argv[1],"--writers")) return race_check203();
    if (!std::strcmp(argv[1],"--receipts")) return receipts208();
    if (!std::strcmp(argv[1],"--rotate")) return rollover208();
    if (!std::strcmp(argv[1],"--cycles")) return cycles208();
    return entry204(argc,argv);
}
