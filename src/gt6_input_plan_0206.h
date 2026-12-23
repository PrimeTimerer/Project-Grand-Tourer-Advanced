#pragma once
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>

inline bool gt6_cohort_enabled207()
{
    static const bool on=[] {
        const char* wide=std::getenv("GT6_JOB_COHORT_0207");
        return wide && !std::strcmp(wide,"1");
    }();
    return on;
}

// A car submit announces independent input production. This structure
// contains no pointers, LS data, output permission or guest identifiers
// usable as a worker slot. Actual work still requires a sealed job.
struct Gt6InputPlan206 {
    struct Member { uint32_t id, generation; uint64_t batch; };
    std::atomic_flag busy=ATOMIC_FLAG_INIT;
    uint64_t run=0;
    uint32_t race=0,view=0,present=0,size=0;
    Member members[16]{};
    uint64_t announce(uint64_t session,uint32_t race_id,uint32_t view_id,
                      uint32_t frame,uint32_t owner,uint32_t generation,uint64_t submit,
                      bool wide=gt6_cohort_enabled207(),bool scene_wide=false)
    {
        if (!session || !race_id || !view_id || !frame || !owner || !generation || !submit ||
            busy.test_and_set(std::memory_order_acquire)) return 0;
        struct Release {
            std::atomic_flag& flag;
            ~Release(){flag.clear(std::memory_order_release);}
        } release{busy};
        if (run!=session || race!=race_id || view!=view_id || present!=frame) {
            run=session;race=race_id;view=view_id;present=frame;size=0;
        }
        for (uint32_t i=0;i<size;++i)
            if (members[i].id==owner)
                return members[i].generation==generation ? members[i].batch : 0;
        if (size==16u) return 0;
        const auto group=(size&(scene_wide ? 15u : wide ? 7u : 3u)) ? members[size-1u].batch : submit;
        members[size++]={owner,generation,group};
        return group;
    }
};

inline bool gt6_plan_enabled206()
{
    static const bool on=[] {
        const char* input=std::getenv("GT6_JOB_INPUT_0206");
        const char* mode=std::getenv("GT6_JOB_PIPE_0204");
        const char* early=std::getenv("GT6_INPUT_PLAN_0206");
        return input && !std::strcmp(input,"1") && mode &&
            (!std::strcmp(mode,"1") || !std::strcmp(mode,"2")) &&
            (!early || !std::strcmp(early,"1"));
    }();
    return on;
}
