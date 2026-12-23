#include "gt6_owner_trace_0190.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdio>
#include <cstdlib>

namespace {
constexpr uint32_t spu=3, resident=0x15b62b86, overlay=0x10030;
constexpr uint32_t put_pc=0x9b98, put_ea=0x28000100;
struct Event {
    uint32_t image, module, pc;
    uint64_t start, put;
    int matched;
};
Event observed{};
unsigned calls=0, cases=0;

void check(bool okay,const char* message) {
    if (okay) return;
    std::fprintf(stderr,"0191 clock case=%u: %s\n",cases,message);
    std::abort();
}

void sink(uint32_t image,uint32_t module,uint32_t pc,uint64_t start,uint64_t put,int matched) {
    observed={image,module,pc,start,put,matched};
    ++calls;
}

uint64_t put(uint32_t id,uint32_t image,uint32_t ovl,uint32_t tag,int matched) {
    ++cases;
    const unsigned prior=calls;
    gt6_owner190_note_spu_put(id,image,ovl,put_pc,0,put_ea,16,nullptr);
    check(calls==prior+1,"one sink callback");
    check(observed.image==image && observed.module==tag && observed.pc==put_pc,"sink identity and PC");
    check(observed.matched==matched,"match classification");
    check(matched ? observed.start && observed.put>=observed.start :
                    observed.start==0 && observed.put==1,"timestamp pair");
    return observed.start;
}
}

int main() {
    check(SetEnvironmentVariableA("GT6_SPU_SCOPE_0191","1")!=FALSE,"enable scoped clock");
    gt6_owner190_reset_for_test(nullptr,1,1,1);
    gt6_owner190_set_job_put_sink(sink);

    ++cases;
    gt6_owner190_note_spu_put(spu,resident,overlay,put_pc,0,0,16,nullptr);
    check(calls==0,"zero effective address never reaches sink");
    put(spu,resident,overlay,overlay,0);
    gt6_owner190_note_spu_job_begin(spu,resident,overlay,0x4030,0,1,0,0,1);
    put(spu,resident,overlay,overlay,0);
    gt6_owner191_job_scope(spu,resident,overlay,260,1);
    put(spu,resident,overlay,overlay,0);

    gt6_owner191_job_scope(spu,resident,overlay,249,1);
    const auto start249=put(spu,resident,overlay,249,1);
    put(spu+64,resident,overlay,overlay,0);
    put(spu,resident+1,overlay,overlay,0);
    put(spu,resident,overlay+1,overlay+1,0);

    gt6_owner191_job_scope(spu,resident,overlay,236,0);
    check(put(spu,resident,overlay,249,1)==start249,"wrong module leave preserves clock");
    gt6_owner190_note_spu_job_begin(spu,resident,overlay,0x4030,0,2,0,0,1);
    check(put(spu,resident,overlay,249,1)==start249,"job metadata does not reset the scope clock");
    gt6_owner191_job_scope(spu,resident,overlay,249,0);
    put(spu,resident,overlay,overlay,0);

    gt6_owner191_job_scope(spu,resident,overlay,236,1);
    gt6_owner190_note_spu_job_begin(spu,resident,overlay,0x4030,0,3,0,0,1);
    put(spu,resident,overlay,236,1);
    gt6_owner191_job_scope(spu,resident,overlay,236,0);
    put(spu,resident,overlay,overlay,0);

    gt6_owner190_set_job_put_sink(nullptr);
    gt6_owner190_shutdown();
    std::printf("CLOCK191 CASES=%u SINK_CALLS=%u\n",cases,calls);
}
