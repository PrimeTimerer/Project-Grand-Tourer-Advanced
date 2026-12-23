/* Actual owner provider plus PPU/J/SPU observation hooks, with no game process. */
#include "../../src/gt6_owner_trace_0190.cpp"
#define main owner190_suite
#include "test_owner_0190.cpp"
#undef main

namespace {
enum Case {
    Direct, Forwarded, Nested, NoWrites, ShortGet, ChangedGet, Replaced,
    DuplicateWrite, TimeReversed, FutureWrite, StaleView, StaleRun,
    StaleOwner, WrongProducer, PacketReuse, Disabled
};

uint64_t begin199(uint32_t instance)
{
    return gt6_owner190_begin_car_submit(1, 1, instance, 0x4242u, 0, GT6_PASS_MAIN,
        0, 0, 0, 0, 1920.f, 1080.f, 1.f, 1.f, 0, 0.f, 0.f, 120.f, 2.f, 1, 1);
}

#ifdef OWNER_BRIDGE199
extern "C" int send_put199(uint32_t, uint32_t, uint32_t, uint32_t);
#endif
void sample199(Case kind)
{
#ifdef OWNER_BRIDGE199
    constexpr uint32_t image = 0x15b62b86u, destination = 0x100100u;
#else
    constexpr uint32_t image = 249u, destination = 0x100cu;
#endif
    constexpr uint32_t K = 0x21000000u, M = 0x21001000u, E = 0x21002000u;
    constexpr uint32_t J = 0x30001000u, L = 0x13e0u, packet = 0x21200000u;
    gt6_owner190_reset_for_test(nullptr, 1024, 64, 1);
    gt6_owner190_set_view_state(1, 1, 0, 0, 0, 0);
    gt6_owner190_sync_entry(1, 0x20000100u, 0x20001000u, 0, 0x20010000u,
        0x1001u, 0x20020000u, GT6_OWNER_VT_HUMAN, 0x20030000u, 0, 0, 1, 1);
    gt6_owner190_sync_entry(1, 0x20000200u, 0x20002000u, 1, 0x20011000u,
        0x1002u, 0x20021000u, GT6_OWNER_VT_GROVE, 0x20031000u, 1, 0, 0, 1);
    gcm_chain199_enabled = kind != Disabled && !gt6_vehicle_graph210_enabled();
    auto f = make_fixture(0, K, M, E, 0, 98.f, 1.f, 1.f, 0.5f);
    write_be32(f.j + 12u, destination);
    const uint64_t outer = begin199(0x1001u);
    const uint64_t request = t_submit.qpc;
    CHECK(outer && request);
    if (kind == Nested) {
        const uint64_t nested = begin199(0x1002u);
        CHECK(nested != outer);
        gt6_owner190_end_car_submit();
        CHECK(t_submit.active && t_submit.submit_seq == outer);
    }
    const uint64_t write_qpc = kind == TimeReversed ? request - 1 :
        kind == FutureWrite ? UINT64_MAX : host_qpc_now();
    auto write_j = [&](const uint8_t* bytes) {
        gt6_owner190_note_ppu_j(J, 0, 7, 11, 0x00c2f9ecu, bytes, f.m, f.k, f.e,
                               1, 1, write_qpc);
    };
    const bool age206 = gt6_request206::enabled();
    if (kind == Forwarded || kind == WrongProducer || kind == PacketReuse) {
        const uint64_t model=host_qpc_now();
        gt6_post208::begin(&f,packet,0,model);
        gt6_owner190_note_modelset_submit(packet, 7, 11, 0x008eb400u, f.k, 1, 1, model);
        if (gt6_post208::active()) {
            const auto key=gt6_post208::take(&f,packet);
            CHECK(key.serial && key.submit==outer && key.model==model);
            const auto enter=host_qpc_now();
            const auto before=host_qpc_now();
            gt6_post208::put(key,enter,before,host_qpc_now(),1u,0u);
        }
        if (kind == PacketReuse)
            gt6_owner190_note_modelset_submit(packet, 7, 11, 0x008eb400u, f.k, 1, 1, host_qpc_now());
        gt6_owner190_end_car_submit();
        gt6_owner190_note_spu_job_begin(2, 236, 0, 0x10, packet, 0, 1, 1, host_qpc_now());
        gt6_owner190_note_spu_put(2, 236, kind == WrongProducer ? 1u : 0u, 0x1a434u, 0, J, 96, f.j);
    } else {
        if (age206 && kind == Direct) {
            write_be32(f.j,0);
            gt6_request206::begin_packet(&f,7,J-48u);
        }
        write_j(kind == NoWrites ? nullptr : f.j);
        if (age206 && kind == Direct) {
            constexpr uint32_t tail=J+0x1000u;
            gt6_request206::link_packet(&f,7,J,tail);
            gt6_owner190_note_ppu_j(tail,0,7,12,0x00c2f9ecu,f.j,f.m,f.k,f.e,1,1,host_qpc_now());
            gt6_request206::send_packet(&f,7,J-48u,host_qpc_now());
            JEntry entry{};
            CHECK(lookup_j_entry(J,entry) && entry.issue206 && entry.next206==tail);
            CHECK(!match_packet206(entry,f.j));
            write_be32(f.j,tail);
            CHECK(match_packet206(entry,f.j));
            for (unsigned i=0;i<96u;++i) {
                f.j[i]^=1u;
                CHECK(!match_packet206(entry,f.j));
                f.j[i]^=1u;
            }
            CHECK(lookup_j_entry(tail,entry) && entry.issue206 && !entry.next206);
        }
        if (kind == DuplicateWrite) write_j(f.j);
    }
    auto ctx = make_spu(1, image, 0x5ba0);
    ctx.ls = ctx.ls_store;
    gt6_owner191_job_scope(1, image, 0, 249, 1);
    uint8_t observed[96];
    std::memcpy(observed, f.j, sizeof observed);
    if (kind == ChangedGet) observed[0] ^= 1u;
#ifdef GT6_TEST_ROUTE_0201
    const uint32_t get_pc = 0x5aa4;
#else
    const uint32_t get_pc = ctx.pc;
#endif
    gt6_owner190_note_spu_get(1, image, 0, get_pc, L, J, kind == ShortGet ? 95u : 96u, observed);
    if (kind == Replaced) {
        gt6_owner190_end_car_submit();
        begin199(0x1001u);
        gt6_owner190_note_ppu_j(J, 0, 7, 11, 0x00c2f9ecu, f.j, f.m, f.k, f.e,
                               1, 1, host_qpc_now());
    }
    if (kind != Forwarded && kind != WrongProducer && kind != PacketReuse) gt6_owner190_end_car_submit();
    if (kind == StaleView) gt6_owner190_set_view_state(1, 2, 0, 0, 0, 0);
    if (kind == StaleRun) ++g_run_id;
    if (kind == StaleOwner) {
        gt6_owner190_sync_entry(1, 0x20000400u, 0x20001000u, 0, 0x20010000u,
            0x1001u, 0x20020000u, GT6_OWNER_VT_HUMAN, 0x20030000u, 0, 0, 1, 1);
    }
    gt6_owner192_stage(&ctx, 2);
    CHECK(invoke_5ba0(ctx, L, f.j, 98.f) == f32_bits(98.f));
#ifdef GT6_TEST_ROUTE_0201
    OwnerLinkRecord link{};
    const bool got = g_link_rings[1].pop(link);
    const auto& route = link.route201;
    if (kind == Forwarded && route201_enabled) {
        CHECK(got && link.matched && link.owner_verified && route.write_dma &&
              route.writer == 2 && route.image == 236 && !route.overlay &&
              route.write_pc == 0x1a434 && route.get_pc == get_pc && link.ctx_pc == ctx.pc &&
              route.request && route.request <= route.write && route.write <= route.get &&
              route.get <= link.qpc);
    } else CHECK(!route.write_dma);
    if (kind == Forwarded) write_link_jsonl_line(stdout, link);
#endif
#ifdef OWNER_JOB200
    if (kind == StaleOwner) {
        CHECK(!gcm_tls199.submit && !gcm_tls199.request_qpc && !gcm_tls199.dma);
        CHECK(gcm_job200.dma && gcm_job200.write_qpc == write_qpc &&
              !gcm_job200.submit && !gcm_job200.request_qpc && gcm_job200.address == destination);
        gt6_owner192_stage(&ctx, 4);
        gt6_owner192_stage(&ctx, 5);
        CHECK(send_put199(destination, 0x20000200u, 0x15b0cu, 34u) == 0);
        CHECK(!gcm_job200.dma);
        CHECK(invoke_5ba0(ctx, L, f.j, 98.f) == f32_bits(98.f));
        CHECK(!gcm_job200.dma);
    }
    if (kind == ShortGet || kind == ChangedGet || kind == Replaced ||
        kind == DuplicateWrite || kind == FutureWrite || kind == StaleRun ||
        kind == NoWrites) CHECK(!gcm_job200.dma);
#endif
    if (gt6_vehicle_graph210_enabled()) {
        Gt6VehicleHub210::Lease lease;
        const bool valid=kind==Direct || kind==Forwarded || kind==Nested;
        const auto p=Gt6VehicleHub210::Packet::current();
        CHECK(gt6_vehicle_production210.acquire(lease,p)==valid);
        if (valid) {
            CHECK(gt6_vehicle_production210.current(lease));
            ++gcm_tls206.owner_gen;
            CHECK(!gt6_vehicle_production210.current(lease));
            --gcm_tls206.owner_gen;
            gt6_vehicle_production210.release(lease);
            std::printf("VEHICLE210 OWNER=%u ROUTE=%u STALE_REJECT=1\n",p.owner,unsigned(kind));
        }
    }
    if (kind == Direct || kind == Forwarded || kind == Nested) {
        LsGetSlot get{};
        JEntry j{};
        CHECK(lookup_ls_get(1, L, get) && lookup_j_entry(J, j));
        CHECK(gcm_same206(&gcm_tls206,&gcm_tls192) && gcm_tls206.owner && gcm_tls206.owner_gen);
        if (gt6_plan_enabled206()) CHECK(gcm_tls206.input_plan==outer);
        else CHECK(!gcm_tls206.input_plan);
        if (age206 && kind==Direct) CHECK(gcm_tls206.issued && !gcm_tls206.model);
        if (age206 && kind==Forwarded) CHECK(!gcm_tls206.issued && gcm_tls206.model &&
            gcm_tls206.model<=gcm_tls206.observed && gcm_tls206.observed<=j.put_qpc);
        if (!age206) CHECK(!gcm_tls206.issued && !gcm_tls206.model);
        if (gt6_post208::active() && kind==Forwarded) {
            CHECK(gcm_tls208.run==gcm_tls199.run && gcm_tls208.submit==outer &&
                  gcm_tls208.model==gcm_tls206.model && gcm_tls208.enter>=gcm_tls208.model &&
                  gcm_tls208.enter<=gcm_tls208.before && gcm_tls208.before<=gcm_tls208.post &&
                  gcm_tls208.post<=gcm_tls206.observed && gcm_tls208.advanced==1);
        } else CHECK(!gcm_tls208.submit);
        CHECK(gcm_tls199.submit == outer && gcm_tls199.request_qpc == request &&
              gcm_tls199.write_qpc == j.put_qpc && request <= j.put_qpc && j.put_qpc <= get.qpc);
        CHECK(gcm_tls199.run == gcm_tls192.run && gcm_tls199.scope == gcm_tls192.scope &&
              gcm_tls199.generation == j.j_gen && gcm_tls199.dma == get.dma_seq &&
              gcm_tls199.link == J && gcm_tls199.address == destination);
#ifdef OWNER_BRIDGE199
        gt6_owner192_stage(&ctx, 4);
        gt6_owner192_stage(&ctx, 5);
        CHECK(send_put199(destination, 0x20000200u, 0x15b0cu, 34u) == 0);
        CHECK(!gcm_tls199.submit);
#endif
        CHECK(invoke_5ba0(ctx, L, f.j, 98.f) == f32_bits(98.f));
    }
    CHECK(!gcm_tls199.submit && !gcm_tls199.request_qpc && !gcm_tls199.dma);
    gt6_owner191_job_scope(1, image, 0, 249, 0);
    gt6_owner190_shutdown();
}
} // namespace

#ifdef OWNER_BRIDGE199
extern "C" void issue_origin199()
#else
int main()
#endif
{
#ifndef OWNER_BRIDGE199
    if (gt6_vehicle_graph210_enabled()) {
        _putenv_s("GT6_ADAPTIVE_LOD_0190", "0");
        _putenv_s("GT6_OWNER_SELECT_0194","1");
        CHECK(!gt6_lod_0190_mode() && !gcm_trace192 && !gcm_chain199_enabled);
        CHECK(gt6_owner190_init() && gt6_lod_0190_graph210_enabled());
        gt6_owner190_shutdown();
        for (unsigned c=Direct;c<Disabled;++c) sample199(static_cast<Case>(c));
        CHECK(!gt6_lod_0190_graph210_enabled() && !gcm_trace192 && !gcm_chain199_enabled);
        puts("VEHICLE210 DIRECT=1 FORWARDED=1 NESTED=1 REJECTED=12 LOD=0 TRACE=0 CHAIN=0");
        return 0;
    }
#endif
    _putenv_s("GT6_ADAPTIVE_LOD_0190", "2");
    _putenv_s("GT6_OWNER_WINDOW_0191", "1");
    _putenv_s("GT6_OWNER_SELECT_0194", "1");
    CHECK(gt6_lod_0190_mode() == GT6_LOD_0190_SHADOW);
    gt6_lod_0190_observe_scene_divisor(1, 1);
    gcm_trace192 = 1;
    gcm_chain199_enabled = 1;
#ifdef OWNER_BRIDGE199
#ifdef OWNER_JOB200
    for (Case c : {NoWrites, ShortGet, ChangedGet, Replaced, DuplicateWrite, FutureWrite, StaleRun, StaleOwner})
        sample199(c);
#else
    const char* which206=std::getenv("OWNER_AGE206");
    sample199(which206 && *which206=='2' ? Forwarded : Direct);
#endif
#else
    for (unsigned c = Direct; c <= Disabled; ++c) sample199(static_cast<Case>(c));
    if (gt6_request206::enabled()) {
        constexpr uint32_t header=0x22000000u, first=header+48u;
        gcm_trace192=1;
        gcm_chain199_enabled=gcm_stages200_enabled=1;
        gt6_owner190_reset_for_test(nullptr,1024,64,1);
        uint8_t bytes[96]{};
        const auto emit=[&](uint32_t ea) {
            gt6_owner190_note_ppu_j(ea,0,7,12,0x00c2f9ecu,bytes,nullptr,nullptr,nullptr,1,1,host_qpc_now());
        };
        for (unsigned k=0;k<11u;++k) {
            gt6_request206::begin_packet(bytes,7,header);
            emit(first);
            if (k==0u) gt6_request206::link_packet(bytes,7,first,first);
            if (k==1u) gt6_request206::link_packet(bytes,7,first,first+32u);
            if (k==2u) gt6_request206::link_packet(bytes,7,first+16u,first+256u);
            if (k==3u) gt6_request206::link_packet(bytes,7,first,first+256u);
            if (k==4u) emit(first);
            if (k==5u) ++g_run_id;
            if (k==6u) gt6_request206::link_packet(bytes,7,first,header);
            gt6_request206::send_packet(k==7u?nullptr:bytes,k==8u?8:7,k==9u?header+16u:header,
                                         k==10u?1u:host_qpc_now());
            JEntry j{};
            CHECK(lookup_j_entry(first,j) && !j.issue206);
        }
        gt6_owner190_shutdown();
        puts("OWNER206 BOUND=2 MUTATIONS_REJECTED=96 NEGATIVE=11");
    }
    puts("OWNER199 CASES=16 VALID=3 REJECTED=13 DUPLICATE_GET_REJECTED=3");
    return 0;
#endif
}
