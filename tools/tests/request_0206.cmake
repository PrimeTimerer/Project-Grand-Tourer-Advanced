# Called only after the pinned owner190 / ready204 staging steps succeed.
macro(_gt6_request206_replace anchor replacement)
    string(FIND "${body}" "${anchor}" pos)
    string(FIND "${body}" "${anchor}" rev REVERSE)
    if(pos LESS 0 OR NOT pos EQUAL rev)
        return()
    endif()
    string(REPLACE "${anchor}" "${replacement}" body "${body}")
endmacro()

function(gt6_stage_request206 input output kind result)
    set(${result} FALSE PARENT_SCOPE)
    if(NOT EXISTS "${input}" OR "${input}" STREQUAL "${output}")
        return()
    endif()
    get_filename_component(source_path "${input}" REALPATH)
    get_filename_component(output_path "${output}" REALPATH)
    if(source_path STREQUAL output_path)
        return()
    endif()
    file(SHA256 "${input}" pin)
    if(kind STREQUAL "026")
        # The public 026 owner stage differs by one unrelated omitted hook.
        if((NOT pin STREQUAL "457ccbeb6e27e6a239574c482cbedaa6ad4e80561a5380ea48d934ea934da37d" AND
            NOT pin STREQUAL "dd6cf4077208e93e213ef8de1a8a11eccc9b4f8b4c6d3f1a5d7da6516fee3733") OR NOT EXISTS "${ARGV4}")
            return()
        endif()
        file(SHA256 "${ARGV4}" callee)
        if(NOT callee STREQUAL "6076e0ded1b49c3915b982e104bec09580583b8b6fb25590bdd6810d57bf7ab9")
            return()
        endif()
    elseif(kind STREQUAL "036" AND NOT pin STREQUAL "ebccf4563d77dc684a73b1512a523d6ae5bf24da0ce7f76adf208be4dface5ef")
        return()
    elseif(kind STREQUAL "033" AND NOT pin STREQUAL "5b1b239b13fdc4e14fb8f5b8714f9ba8eb9ed5924843f6df113d542d88de26b7")
        return()
    endif()
    file(READ "${input}" body)
    if(body MATCHES "gt6_request_0206[.]h")
        return()
    endif()
    if(kind STREQUAL "026")
        set(anchor "#include \"gt6_ppu_hooks_0190.h\"")
        _gt6_request206_replace("${anchor}" "${anchor}\n#include \"gt6_request_0206.h\"")
        # Entry label is a backward branch target, so initialize before it.
        set(entry "void func_008EB1E0(ppu_context* ctx) {\n    PPU_MM_SNAP")
        _gt6_request206_replace("${entry}" "#include \"gt6_counter_0206.h\"\n${entry}\n        gt6_request206::Model trace206;")
        set(anchor "        ctx->lr = 0x008EB3F4; func_00C2E574(ctx); DRAIN_TRAMPOLINE(ctx);")
        set(replacement [=[        trace206.before_counter();
        ctx->lr = 0x008EB3F4;
        if (gt6_request206::use_counter()) gt6_request206::increment(ctx,trace206);
        else {
            if (trace206.active) gt6_request206::count(gt6_request206::counter_original);
            func_00C2E574(ctx);
        }
        DRAIN_TRAMPOLINE(ctx);
        trace206.after_counter();]=])
        _gt6_request206_replace("${anchor}" "${replacement}")
        set(anchor "        gt6_owner190_ppu_modelset_submit(ctx);\n        ctx->lr = 0x008EB404; func_008EB160(ctx); DRAIN_TRAMPOLINE(ctx);")
        _gt6_request206_replace("${anchor}" "        trace206.submit();\n${anchor}")
    elseif(kind STREQUAL "036")
        set(anchor "#include \"gt6_ppu_hooks_0190.h\"")
        _gt6_request206_replace("${anchor}" "${anchor}\n#include \"gt6_request_0206.h\"")
        set(anchor "void func_00C2E610(ppu_context* ctx) {\n    PPU_MM_SNAP")
        _gt6_request206_replace("${anchor}" "${anchor}\n        gt6_request206::Flush trace206(ctx->lr);")
        set(anchor [=[        ctx->gpr[11] = vm_read32(ctx->gpr[31] + 0x28);
        ctx->gpr[27] = (int64_t)(int32_t)(0);]=])
        _gt6_request206_replace("${anchor}" "${anchor}\n        trace206.observe(ctx, (uint32_t)ctx->gpr[11]);")
        set(anchor "        ctx->lr = 0x00C2E6CC; func_00C2B474(ctx); DRAIN_TRAMPOLINE(ctx);")
        _gt6_request206_replace("${anchor}" "        if (trace206.matched) gt6_request206::send_packet(ctx, (uint32_t)ctx->gpr[31], trace206.matched, gt6_request206::stamp());\n${anchor}\n        trace206.post();")
        set(anchor "loc_00C2E6DC:")
        _gt6_request206_replace("${anchor}" "${anchor}\n        trace206.fallback();")
        set(anchor [=[        ctx->lr = 0x00C2F89C; func_00C44AAC(ctx); DRAIN_TRAMPOLINE(ctx);
        vm_write32(ctx->gpr[28] + 0x2C, ctx->gpr[31]);
        ctx->gpr[4] = ctx->gpr[3] + (int64_t)(0x30);
        ctx->gpr[31] = ctx->gpr[3] | ctx->gpr[3];
        vm_write32(ctx->gpr[28] + 0x28, ctx->gpr[3]);]=])
        _gt6_request206_replace("${anchor}" "${anchor}\n        gt6_request206::create_pending(ctx, (uint32_t)ctx->gpr[3]);\n        if (gt6_request206::enabled()) gt6_request206::begin_packet(ctx, (uint32_t)ctx->gpr[28], (uint32_t)ctx->gpr[3]);")
        set(anchor [=[        vm_write32(ctx->gpr[9] + 0x0, ctx->gpr[3]);
        vm_write32(ctx->gpr[28] + 0x2C, ctx->gpr[29]);
        vm_write32(ctx->gpr[28] + 0x30, ctx->gpr[3]);]=])
        _gt6_request206_replace("${anchor}" "${anchor}\n        if (gt6_request206::enabled()) gt6_request206::link_packet(ctx, (uint32_t)ctx->gpr[28], (uint32_t)ctx->gpr[9], (uint32_t)ctx->gpr[3]);")
        # Pin the real unsigned compare, branch on GT (CR0 bit 2), and LR.
        set(anchor [=[        ctx->gpr[0] = (int64_t)(int32_t)((uint32_t)0x4 << 16);
        { uint64_t a = (uint32_t)ctx->gpr[29]; uint64_t b = (uint32_t)ctx->gpr[0]; uint32_t cr_val = ((a < b) ? 8 : (a > b) ? 4 : 2) | ((ctx->xer >> 31) & 1u); ctx->cr = (ctx->cr & ~(0xFu << 0)) | (cr_val << 0); }
        if ((!((ctx->cr >> 2) & 1))) goto loc_00C2F800;
        ctx->lr = 0x00C2F800; func_00C2E610(ctx); DRAIN_TRAMPOLINE(ctx);
loc_00C2F800:]=])
        _gt6_request206_replace("${anchor}" "${anchor}")
    elseif(kind STREQUAL "033")
        set(anchor "#include \"gt6_request_0204.h\"")
        _gt6_request206_replace("${anchor}" "${anchor}\n#include \"gt6_request_0206.h\"")
        set(anchor "    uint64_t _retries203=0, _scans203=0;")
        _gt6_request206_replace("${anchor}" "${anchor}\n    gt6_request206::Queue trace206(ctx->lr);")
        set(anchor "        if (((ctx->cr >> 1) & 1)) { ++_retries203; goto loc_00B329CC; }")
        _gt6_request206_replace("${anchor}" "${anchor}\n        trace206.commit(_retries203);")
        set(anchor [=[        ctx->lr = 0x00B32A0C;
        if (gt6_req_ready_enabled204()) gt6_req_ready204(ctx);
        else func_00B318F4(ctx);
        DRAIN_TRAMPOLINE(ctx);]=])
        _gt6_request206_replace("${anchor}" "        trace206.ready_begin();\n${anchor}\n        trace206.ready_return();")
        set(anchor "loc_00B32A28:")
        _gt6_request206_replace("${anchor}" "${anchor}\n        trace206.ready_skip();")
    else()
        return()
    endif()
    string(SHA256 wanted "${body}")
    set(old "")
    if(EXISTS "${output}")
        file(SHA256 "${output}" old)
    endif()
    if(NOT old STREQUAL wanted)
        get_filename_component(dst "${output_path}" DIRECTORY)
        file(MAKE_DIRECTORY "${dst}")
        file(WRITE "${output}" "${body}")
    endif()
    set(${result} TRUE PARENT_SCOPE)
endfunction()
