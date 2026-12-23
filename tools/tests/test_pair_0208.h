/* Link only to the isolated PPU fixture, never to a game process. */
__declspec(dllimport) unsigned queue_work208(unsigned arm, unsigned depth, unsigned calls);

static void coupled208(ID3D12PipelineState* pso)
{
    const ULONGLONG limit = GetTickCount64() + 30000u;
    const int saved = g_ld_pull_wide208;
    LARGE_INTEGER hz;
    CHECK151(QueryPerformanceFrequency(&hz));
    /* 0190 and 0193 recorded zero vertex-ring flushes. Exercise the room
     * case here, not an artificial pressure stall. Depths are stress bins,
     * not estimates of model queue occupancy from those captures. */
    static const u32 depths[] = {1,3,7,15,31,63,127};
    const u32 calls = 256u;
    for (u32 pair = 0; pair < 4u; ++pair) {
        for (u32 pass = 0; pass < 2u; ++pass) {
            const u32 arm = pass ^ (pair & 1u);
            g_ld_pull_wide208 = (int)arm;
            for (u32 frame = 0; frame <= 120u; ++frame) {
                const u32 k = frame % CASES208;
                rsx_vertex_pull_plan plan;
                ld_vs_draw draw;
                plan208(&plan, &draw, k ? k + 8u : 6u, k == 0u);
                g.vb_used = (frame % 16u) * (512u << 10);
                g.ib_used = 0;
                const u32 deep = depths[frame % 7u];
                LARGE_INTEGER t0, t1;
                ULONG64 a, b, c, d;
                const HANDLE thread = GetCurrentThread();
                CHECK151(QueryPerformanceCounter(&t0) && QueryThreadCycleTime(thread,&a));
                const unsigned free_count = queue_work208(arm,0u,calls);
                CHECK151(QueryThreadCycleTime(thread,&b));
                const unsigned probes = queue_work208(arm,deep,calls);
                CHECK151(QueryThreadCycleTime(thread,&c));
                ld_delta_draw197 delta = {0};
                ld_imm_draw201 imm = {0};
                ld_pull_entry* entry = NULL;
                int reuse = 0, admitted = 0, compact = 0;
                u32 packed = 0, words = 0;
                ld_pack_layout204 layout;
                const int route = ld_pull_route207(&plan,&draw,PRIM_TRIANGLES,&words,&layout);
                CHECK151(route == LD_PULL_STAGE_LEGACY207);
                CHECK151(ld_pull_stage204(&plan,draw.span,words,pso,&delta,&imm,&entry,&reuse,
                                          &admitted,&packed,&compact));
                CHECK151(QueryThreadCycleTime(thread,&d) && QueryPerformanceCounter(&t1));
                CHECK151(free_count == calls && probes == (deep+1u)*calls);
                CHECK151(!entry && !delta.slot && !imm.slot && !packed && !compact);
                CHECK151(GetTickCount64() < limit && d > c && c > b && b > a);
                if (!frame) continue;
                if (frame <= 9u) validate208(&plan,g.vb_mapped+g.vb_used,plan.bytes,draw.span);
                printf("COUPLED208 PAIR=%u ARM=%u FRAME=%u DEPTH=%u CALLS=%u PROBES=%u BYTES=%u "
                       "FREE=%llu WALK=%llu VB=%llu TOTAL=%llu TICKS=%lld HZ=%lld\n",
                       pair,arm,frame,deep,2u*calls,free_count+probes,plan.bytes,b-a,c-b,d-c,d-a,
                       t1.QuadPart-t0.QuadPart,hz.QuadPart);
            }
        }
    }
    g.vb_used = 0;
    g.ib_used = 0;
    g_ld_pull_wide208 = saved;
    fflush(stdout);
}
