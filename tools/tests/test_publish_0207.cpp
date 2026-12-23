// Both arms use the 0206 queue and original CAS/notification body. Only
// the entrance to the slot walk changes. Trace every address, callback,
// register snapshot and SC attempt on the differential arm.
#define main entry204
#include "test_request_0204.cpp"
#undef main
#include "walk207.inc"

static int compare207()
{
    unsigned cases=0, loads=0, attempts=0;
    unsigned by_caller[2]={};
    for (unsigned k=0;k<2u;++k) {
        caller207=k ? 0x00C2B498u : 0x008EB19Cu;
        for (unsigned style=0;style<12;++style) {
            for (unsigned depth : {0u,1u,2u,3u,4u,5u,7u,16u,31u,63u,128u,511u}) {
                for (unsigned start : {0u,1u,15u}) {
                    ppu_context a{},b{};
                    auto x=sample203(old204,style,depth,start,a);
                    std::memcpy(mirror203,arena203,capacity203);
                    const auto y=sample203(new204,style,depth,start,b);
                    REQUIRE203(!std::memcmp(mirror203,arena203,capacity203));
                    REQUIRE203(!std::memcmp(&a,&b,sizeof a));
                    REQUIRE203(x.hash==y.hash && x.slow==y.slow && x.heads==y.heads &&
                               x.slots==y.slots && x.ready==y.ready && x.cas==y.cas);
                    if (style>=6u && style!=9u) REQUIRE203(!y.found);
                    by_caller[k]+=y.found; attempts+=y.found; loads+=y.slots; ++cases;
                }
            }
        }
    }
#ifdef OBSERVE203
    REQUIRE203((attempts!=0u)==gt6_publish_on207(0x008EB19Cu));
#endif
    std::printf("PUBLISH207 CASES=%u FAST=%u MODEL=%u AGGREGATE=%u SLOT_READS=%u VM_DIFF=0 REG_DIFF=0 ORDER_DIFF=0\n",
        cases, attempts, by_caller[0], by_caller[1], loads);
    return attempts ? 0 : 3;
}
int main(int argc,char** argv)
{
    if(argc!=2) return 2;
    if(!std::strcmp(argv[1],"--walk")) return compare207();
    if(!std::strcmp(argv[1],"--writers")) return race_check203();
    if(!std::strcmp(argv[1],"--cycles")) return bench203();
    return entry204(argc,argv);
}
