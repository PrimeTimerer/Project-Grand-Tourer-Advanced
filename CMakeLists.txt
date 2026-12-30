cmake_minimum_required(VERSION 3.20)
project(GT6Recomp
    VERSION 0.1.0
    LANGUAGES C CXX
    DESCRIPTION "Recompiled PS3 game project (ps3recomp)"
)

# ---------------------------------------------------------------------------
# Standards
# ---------------------------------------------------------------------------
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Prefer Ninja if available
if(NOT CMAKE_GENERATOR MATCHES "Ninja" AND NOT DEFINED ENV{CMAKE_GENERATOR})
    message(STATUS "Tip: use -G Ninja for faster builds")
endif()

# ---------------------------------------------------------------------------
# The two directories this project is built from
# ---------------------------------------------------------------------------
# PS3RECOMP_DIR is the toolkit checkout: include/, runtime/, libs/, tools/.
# RECOMP_DIR is where the lifter's output for THIS game lives. They are
# separate on purpose -- a port keeps its generated code in its own tree and
# points at whatever toolkit checkout it is building against:
#
#   cmake -B build -G Ninja \
#         -DPS3RECOMP_DIR=/path/to/ps3recomp \
#         -DRECOMP_DIR=/path/to/my_game/recompiled
#
if(NOT DEFINED PS3RECOMP_DIR)
    # Default: the ps3recomp submodule next to this file
    get_filename_component(PS3RECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ps3recomp" ABSOLUTE)
endif()
get_filename_component(PS3RECOMP_DIR "${PS3RECOMP_DIR}" ABSOLUTE)


set(RECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/recompiled" CACHE PATH
    "Directory holding the lifter's output: ppu_recomp.h and the lifted sources")
get_filename_component(RECOMP_DIR "${RECOMP_DIR}" ABSOLUTE)

# Port sources live under src/ in the public repository layout (keeping the root directory clean)
# and at the repository root in flat development checkouts.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")
    set(GT6_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")
else()
    set(GT6_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

message(STATUS "ps3recomp SDK:   ${PS3RECOMP_DIR}")
message(STATUS "Lifted output:   ${RECOMP_DIR}")

if(NOT EXISTS "${RECOMP_DIR}/ppu_recomp.h")
    message(FATAL_ERROR
        "No ppu_recomp.h in ${RECOMP_DIR}.\n"
        "That header and the lifted sources beside it are what "
        "tools/ppu_lifter.py writes. Run the lifter, drop its output there, "
        "or point -DRECOMP_DIR= at wherever it already is.")
endif()

# The lifted translation units. A game's lift is hundreds of generated files,
# so they are globbed rather than listed; re-run CMake after a fresh lift.
file(GLOB RECOMP_SOURCES CONFIGURE_DEPENDS
    "${RECOMP_DIR}/*.c"
    "${RECOMP_DIR}/*.cpp"
)
if(NOT RECOMP_SOURCES)
    message(FATAL_ERROR
        "${RECOMP_DIR} has a ppu_recomp.h but no .c or .cpp beside it. The "
        "lifted functions and the function table live in those; without them "
        "there is nothing to run.")
endif()
list(LENGTH RECOMP_SOURCES RECOMP_SOURCE_COUNT)
message(STATUS "Lifted sources:  ${RECOMP_SOURCE_COUNT} file(s)")

# ---------------------------------------------------------------------------
# ps3recomp runtime library
# ---------------------------------------------------------------------------
# Built from source as a subdirectory rather than imported as a prebuilt
# archive. A static library carries none of its own link requirements, so an
# imported one arrives without SDL2, pthreads, the Metal frameworks or the
# Winsock/XInput imports -- the link then fails on every platform for a
# different reason. add_subdirectory hands all of that over with the target.
add_subdirectory("${PS3RECOMP_DIR}" "${CMAKE_BINARY_DIR}/ps3recomp_sdk"
                 EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------------------
# The HLE NID table
# ---------------------------------------------------------------------------
# Maps each firmware import NID onto the handler in the runtime that answers
# it. A port may keep a hand-curated one beside its lift; otherwise generate
# the canonical every-module table, which is what the toolkit's own boot
# harness uses.
if(EXISTS "${RECOMP_DIR}/ppu_hle_nids.cpp")
    set(HLE_NID_TABLE "${RECOMP_DIR}/ppu_hle_nids.cpp")
    message(STATUS "HLE NID table:   ${HLE_NID_TABLE}")
else()
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    set(HLE_NID_TABLE "${CMAKE_CURRENT_BINARY_DIR}/ppu_hle_nids.cpp")
    # The generator discovers handlers from library definitions. Rebuild when
    # an existing module changes, and reconfigure when a new module is added.
    file(GLOB_RECURSE HLE_NID_SOURCES CONFIGURE_DEPENDS
        "${PS3RECOMP_DIR}/libs/*.c")
    # A removed input cannot make the output older than a remaining dependency.
    # Track the list itself so deletions also remove stale handler references.
    set(HLE_NID_SOURCE_LIST "${CMAKE_CURRENT_BINARY_DIR}/hle_nid_sources.txt")
    file(GENERATE OUTPUT "${HLE_NID_SOURCE_LIST}" CONTENT "${HLE_NID_SOURCES}\n")
    add_custom_command(
        OUTPUT "${HLE_NID_TABLE}"
        COMMAND "${Python3_EXECUTABLE}"
                "${PS3RECOMP_DIR}/tools/gen_hle_nids.py"
                --out "${HLE_NID_TABLE}" --all
        DEPENDS "${PS3RECOMP_DIR}/tools/gen_hle_nids.py"
                "${PS3RECOMP_DIR}/tools/nid_database.py"
                ${HLE_NID_SOURCES} "${HLE_NID_SOURCE_LIST}"
        COMMENT "Generating the HLE NID -> handler table")
    message(STATUS "HLE NID table:   generated (every module)")
endif()

# ---------------------------------------------------------------------------
# The game executable
# ---------------------------------------------------------------------------
# The PPU boot scaffold is compiled here rather than taken from the runtime
# library: every one of these files #includes the lifter's per-game
# ppu_recomp.h, so they can only be built against a particular lift.
set(PS3RECOMP_SCAFFOLD
    "${PS3RECOMP_DIR}/runtime/ppu/ppu_loader.cpp"
    "${PS3RECOMP_DIR}/runtime/ppu/ppu_hle.cpp"
    "${PS3RECOMP_DIR}/runtime/ppu/ppu_fs.cpp"
    "${PS3RECOMP_DIR}/runtime/ppu/ppu_sysprx.cpp"
)

# ---------------------------------------------------------------------------
# Lifted SPU images (optional)
# ---------------------------------------------------------------------------
# A title that runs SPU work gets its images lifted into <SPU_DIR>/<image>/ by
# tools/spu_lifter.py, with a registration TU generated by
# tools/build_spu_workloads.py. cellSpurs dispatches them by content
# fingerprint, so the generated table is keyed to the images THIS build ships:
# a table generated from another release registers signatures that can never
# match, which is worse than shipping none. Both the table and the job-module
# registry self-register from constructors and are therefore optional -- a tree
# that has not lifted its SPU images yet configures and links without them.
set(SPU_DIR "${CMAKE_CURRENT_SOURCE_DIR}/spu" CACHE PATH
    "Directory holding the lifted SPU images (<SPU_DIR>/<image>/spu_recomp.c)")
option(PORT_ENABLE_SPU "Compile and register the title's lifted SPU images" ON)

set(PORT_SPU_INPUTS "" CACHE STRING
    "Input files to scan for all embedded SPU ELF programs (semicolon-separated decrypted ELF/PRX/data paths)")
# BEGIN UPPER188
# Keep the lift immutable. Fail closed on a changed call chain or an ambiguous
# insertion site. Only the build-local copy is compiled, in the original order.
function(gt6_stage_upper188 input output result)
    set(${result} FALSE PARENT_SCOPE)
    set(_job189_ready FALSE PARENT_SCOPE)
    set(_prefix200_ready FALSE PARENT_SCOPE)
    set(_lead201_ready FALSE PARENT_SCOPE)
    if(NOT EXISTS "${input}")
        return()
    endif()
    file(READ "${input}" body)
    set(prefix "void jobmod_9039b3cc346b_e0030_spu_func_0000")
    string(FIND "${body}" "${prefix}99D0(" first)
    string(FIND "${body}" "${prefix}9B80(" last)
    set(anchor "${prefix}9A38(spu_context* ctx) {")
    string(FIND "${body}" "${anchor}" pos)
    string(FIND "${body}" "${anchor}" rev REVERSE)
    if(first LESS 0 OR last LESS_EQUAL first OR pos LESS first OR pos GREATER_EQUAL last OR NOT pos EQUAL rev)
        return()
    endif()
    math(EXPR length "${last} - ${first}")
    string(SUBSTRING "${body}" ${first} ${length} chain)
    string(SHA256 digest "${chain}")
    if(NOT digest STREQUAL "a07ee2924cb5d1bd312b8bdad5b8c24dcc53968afbaf87994dd6a844efc919e3")
        return()
    endif()
    string(REPLACE "${anchor}" "#include \"gt6_upper_0188.h\"\n${anchor}\n        gt6_native_smoothmesh_upper_0188(ctx);" staged "${body}")
    # 0189 also relies on the 4030 entry, 61D8 producer and 40DC exit.
    # Keep the 0188 path when only the wider contract changed.
    string(SHA256 image_hash "${body}")
    if(image_hash STREQUAL "2aa6811d5703c0394138372ab9a6c708cbbf5fcf328f8753c6b4b8a99d04fd83")
        # Validate the loop digests independently before adding any hooks.
        # No file writes to the guest source and no intermediate on disk.
        get_filename_component(_body_root "${input}/../../.." ABSOLUTE)
        set(_body_tool "${_body_root}/tools/tests/prepare_pipe_0210.py")
        if(NOT EXISTS "${_body_tool}")
            set(_body_tool "${_body_root}/tools/tests/prepare_producer_0209.py")
        endif()
        if(NOT EXISTS "${_body_tool}")
            set(_body_tool "${_body_root}/tools/tests/prepare_lead_0208.py")
        endif()
        if(NOT EXISTS "${_body_tool}")
            set(_body_tool "${_body_root}/tools/tests/prepare_pipeline_0204.py")
        endif()
        if(NOT EXISTS "${_body_tool}")
            set(_body_tool "${_body_root}/tools/tests/prepare_spuprod_0194.py")
        endif()
        if(NOT EXISTS "${_body_tool}")
            set(_body_tool "${_body_root}/tools/tests/prepare_body_0192.py")
        endif()
        if(EXISTS "${_body_tool}")
            if(NOT Python3_EXECUTABLE)
                find_package(Python3 COMPONENTS Interpreter REQUIRED)
            endif()
            execute_process(COMMAND "${Python3_EXECUTABLE}" -B "${_body_tool}" --stage "${input}" -
                RESULT_VARIABLE _body_rc OUTPUT_VARIABLE _body_text ENCODING UTF-8)
            if(NOT _body_rc EQUAL 0)
                message(FATAL_ERROR "Could not verify the img249 body specialization")
            endif()
            string(REPLACE "${anchor}" "#include \"gt6_upper_0188.h\"\n${anchor}\n        gt6_native_smoothmesh_upper_0188(ctx);" staged "${_body_text}")
        endif()
        set(entry "${prefix}4030(spu_context* ctx) {")
        set(exit_site "${prefix}40DC(spu_context* ctx) {")
        set(selected "        ctx->gpr[83] = spu_sf(ctx->gpr[80], ctx->gpr[124]);\n        if (ctx->gpr[16]._u32[0] == 0) { SPU_DIRECT(ctx, 0x9A38,")
        string(FIND "${body}" "${selected}" found)
        string(FIND "${body}" "${selected}" last_found REVERSE)
        if(found GREATER first AND found LESS pos AND found EQUAL last_found)
            string(REPLACE "${entry}" "#include \"gt6_job_0189.h\"\n#include \"gt6_owner_trace_0190.h\"\n${entry}\n        if (!ctx->irq_frame) gt6_owner191_job_scope(ctx->spu_id, (uint32_t)ctx->image_id, (uint32_t)ctx->resident_ovl, 249u, 1);\n        gt6_job189_enter(ctx);" staged "${staged}")
            string(REPLACE "${exit_site}" "${exit_site}\n        gt6_job189_leave(ctx);\n        if (!ctx->irq_frame) gt6_owner191_job_scope(ctx->spu_id, (uint32_t)ctx->image_id, (uint32_t)ctx->resident_ovl, 249u, 0);" staged "${staged}")
            string(REPLACE "\n        if" "\n        gt6_job189_select(ctx);\n        if" hook "${selected}")
            string(REPLACE "${selected}" "${hook}" staged "${staged}")
            set(_job189_ready TRUE PARENT_SCOPE)
            # A fallback to the 0192 generator has no early split. Enable
            # the consumer and pool together only with all five back edges.
            string(REGEX MATCHALL "gt6_job200_ready\\(ctx, 0x13220u\\)" _split0 "${staged}")
            string(REGEX MATCHALL "gt6_job200_ready\\(ctx, 0x13790u\\)" _split1 "${staged}")
            list(LENGTH _split0 _n0)
            list(LENGTH _split1 _n1)
            if(_n0 EQUAL 3 AND _n1 EQUAL 2)
                set(_prefix200_ready TRUE PARENT_SCOPE)
                string(REGEX MATCHALL "gt6_job_split_at\\(ctx->gpr\\[(55|38)\\]\\._u32\\[0\\]\\)" _sites201 "${staged}")
                list(LENGTH _sites201 _count201)
                list(FIND _sites201 "gt6_job_split_at(ctx->gpr[55]._u32[0])" _idx201_a)
                list(FIND _sites201 "gt6_job_split_at(ctx->gpr[38]._u32[0])" _idx201_b)
                if(_count201 EQUAL 2 AND _idx201_a GREATER_EQUAL 0 AND _idx201_b GREATER_EQUAL 0)
                    set(_lead201_ready TRUE PARENT_SCOPE)
                endif()
            endif()
            # The full-image hash pins both the S broadcast and the unique call.
            set(fill_site "${prefix}6688(spu_context* ctx) {")
            string(REPLACE "${fill_site}" "#include \"gt6_img249_fill_0190.h\"\n${fill_site}\n        (void)gt6_img249_fill_prefix(ctx);" staged "${staged}")
            set(link_site "        ctx->gpr[0] = spu_link(0x5BA4);")
            string(REPLACE "#include \"gt6_job_0189.h\"" "#include \"gt6_job_0189.h\"\n#define GT6_LOD_0190_SPU_ADAPTER\n#include \"gt6_lod_0190.h\"" staged "${staged}")
            string(REPLACE "${link_site}" "        if (__atomic_load_n(&gt6_eval_trace192, __ATOMIC_RELAXED)) gt6_eval_ready194 = 0;\n        gt6_lod_link190(ctx);\n${link_site}" staged "${staged}")
            # Keep all lift changes behind the full 249 image hash above.
            set(entry192 "void jobmod_9039b3cc346b_e0030_spu_func_00012F50(spu_context* ctx) {")
            string(REPLACE "${entry192}" "#include \"gt6_img249_producer_0192.h\"\n${entry192}\n        if (gt6_img249_producer_12f50(ctx)) { SPU_RET(ctx); }" staged "${staged}")
            foreach(mark192 "05B10|2" "05CA0|5" "15AA4|6")
                string(REPLACE "|" ";" fields192 "${mark192}")
                list(GET fields192 0 pc192)
                list(GET fields192 1 phase192)
                set(site192 "void jobmod_9039b3cc346b_e0030_spu_func_000${pc192}(spu_context* ctx) {")
                string(REPLACE "${site192}" "${site192}\n        if (gt6_owner_scope210()) gt6_owner192_stage(ctx, ${phase192}u);" staged "${staged}")
            endforeach()
            foreach(eval192 "BE38|1" "C158|0")
                string(REPLACE "|" ";" fields192 "${eval192}")
                list(GET fields192 0 pc192)
                list(GET fields192 1 entering192)
                set(site192 "${prefix}${pc192}(spu_context* ctx) {")
                string(REPLACE "${site192}" "${site192}\n        if (__atomic_load_n(&gt6_eval_trace192, __ATOMIC_RELAXED) && gt6_eval_ready194) gt6_owner192_eval(ctx, ${entering192});" staged "${staged}")
            endforeach()
            set(ret192 "spu_drain_call(ctx, 0x5BA4); ctx->host_depth--; spu_img_restore(ctx, _si); }")
            string(REPLACE "${ret192}" "${ret192}\n        if (gt6_owner_scope210()) gt6_owner192_stage(ctx, 4u);" staged "${staged}")
            set(tag192 "void jobmod_9039b3cc346b_e0030_spu_func_00015AAC(spu_context* ctx) {\n        ctx->gpr[2] = spu_rdch(ctx, MFC_RdTagStat);")
            string(REPLACE "${tag192}" "${tag192}\n        if (gt6_owner_scope210()) gt6_owner192_stage(ctx, 7u);" staged "${staged}")
        endif()
    endif()
    string(SHA256 wanted "${staged}")
    set(old "")
    if(EXISTS "${output}")
        file(SHA256 "${output}" old)
    endif()
    if(NOT old STREQUAL wanted)
        file(WRITE "${output}" "${staged}")
    endif()
    set(${result} TRUE PARENT_SCOPE)
endfunction()
# END UPPER188

# BEGIN COPY190
# Optimize only the existing local-register loop in the reviewed image.
function(gt6_stage_img236_0190 input output result)
    set(${result} FALSE PARENT_SCOPE)
    if(NOT EXISTS "${input}")
        return()
    endif()
    file(READ "${input}" body)
    string(SHA256 digest "${body}")
    if(NOT digest STREQUAL "795b41f31747007b7113487bff63e97e7de4db7119235bacee637ca5d4b143f6")
        return()
    endif()
    set(entry "void jobmod_44ed3fe39dae_e0030_spu_func_00025A00(spu_context* ctx) {")
    set(scope_entry "void jobmod_44ed3fe39dae_e0030_spu_func_00004030(spu_context* ctx) {")
    set(scope_exit "void jobmod_44ed3fe39dae_e0030_spu_func_000040DC(spu_context* ctx) {")
    set(label "pdi_rz_loc_00025A00:")
    get_filename_component(_last_root "${input}/../../.." ABSOLUTE)
    set(_last_tool "${_last_root}/tools/tests/prepare_img236_0209.py")
    if(NOT EXISTS "${_last_tool}")
        set(_last_tool "${_last_root}/tools/tests/prepare_img236_0194.py")
    endif()
    if(EXISTS "${_last_tool}")
        if(NOT Python3_EXECUTABLE)
            find_package(Python3 COMPONENTS Interpreter REQUIRED)
        endif()
        execute_process(COMMAND "${Python3_EXECUTABLE}" -B "${_last_tool}" --stage "${input}" -
            RESULT_VARIABLE _last_rc OUTPUT_VARIABLE staged ENCODING UTF-8)
        if(NOT _last_rc EQUAL 0)
            message(FATAL_ERROR "Could not verify img236 final state")
        endif()
    else()
        string(REPLACE "${entry}" "#include \"gt6_img236_0190.h\"\n${entry}" staged "${body}")
        string(REPLACE "${label}" "        gt6_img236_prefix190(ctx, &gpr_52, &gpr_53, &gpr_55, gpr_56, gpr_57);\n${label}" staged "${staged}")
    endif()
    string(REPLACE "${scope_entry}" "#include \"gt6_owner_trace_0190.h\"\n${scope_entry}\n        if (!ctx->irq_frame) gt6_owner191_job_scope(ctx->spu_id, (uint32_t)ctx->image_id, (uint32_t)ctx->resident_ovl, 236u, 1);" staged "${staged}")
    string(REPLACE "${scope_exit}" "${scope_exit}\n        if (!ctx->irq_frame) gt6_owner191_job_scope(ctx->spu_id, (uint32_t)ctx->image_id, (uint32_t)ctx->resident_ovl, 236u, 0);" staged "${staged}")
    string(SHA256 wanted "${staged}")
    set(old "")
    if(EXISTS "${output}")
        file(SHA256 "${output}" old)
    endif()
    if(NOT old STREQUAL wanted)
        file(WRITE "${output}" "${staged}")
    endif()
    set(${result} TRUE PARENT_SCOPE)
endfunction()
# END COPY190

# BEGIN DMA195
# Stage only the verified straight-line channel arguments. The input may
# already contain earlier specializations. Never modify the source lift.
function(gt6_stage_dma195 input output tool ready)
    set(${ready} FALSE PARENT_SCOPE)
    if(NOT EXISTS "${tool}")
        return()
    endif()
    if(NOT Python3_EXECUTABLE)
        find_package(Python3 COMPONENTS Interpreter REQUIRED)
    endif()
    execute_process(COMMAND "${Python3_EXECUTABLE}" -B "${tool}" --stage "${input}" -
        RESULT_VARIABLE result OUTPUT_VARIABLE body ERROR_VARIABLE why ENCODING UTF-8)
    if(NOT result EQUAL 0)
        message(STATUS "DMA argument fusion skipped for ${input} (${why})")
        return()
    endif()
    string(SHA256 wanted "${body}")
    set(old "")
    if(EXISTS "${output}")
        file(SHA256 "${output}" old)
    endif()
    if(NOT old STREQUAL wanted)
        file(WRITE "${output}" "${body}")
    endif()
    set(${ready} TRUE PARENT_SCOPE)
endfunction()
# END DMA195

set(_upper_ready FALSE)
set(_job189_ready FALSE)
set(_prefix200_ready FALSE)
set(_lead201_ready FALSE)
set(SPU_SOURCES "")
set(GT6_NATIVE_SPU_SOURCES "")
if(PORT_ENABLE_SPU AND PORT_SPU_INPUTS)
    include("${PS3RECOMP_DIR}/cmake/PS3RecompSPU.cmake")
    ps3recomp_generate_spu("${CMAKE_CURRENT_BINARY_DIR}/generated_spu" ${PORT_SPU_INPUTS})
    list(APPEND SPU_SOURCES ${SPU_GENERATED_SOURCES}
         "${PS3RECOMP_DIR}/runtime/spu/spu_dispatch_mt.c")
    # The game's SPU job modules (56 "C0DEC0DE" images embedded in EMAIN.ELF, streamed to LS 0x4000 by its job
    # manager), lifted into spu_jobs/ by ps3recomp/tools/lift_jobmods.py --engine-elf (NOTES.md has the command).
    # jobmods_register.c registers each from a constructor; present only once the lift has been run.
    # PORT_ENABLE_JOBMODS=OFF leaves them to the SPU interpreter.
    option(PORT_ENABLE_JOBMODS "Compile and register the lifted SPU job modules in spu_jobs/" ON)
    file(GLOB JOBMOD_LIFTED CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/spu_jobs/*/spu_recomp.c")
    if(PORT_ENABLE_JOBMODS AND JOBMOD_LIFTED AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/spu_jobs/jobmods_register.c")
        set(_args_tool "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/prepare_img224_0195.py")
        set(_args_dir "${CMAKE_CURRENT_SOURCE_DIR}/spu_jobs/jobmod_a8dec1c06729_e0030")
        set(_args_src "${_args_dir}/spu_recomp.c")
        list(FIND JOBMOD_LIFTED "${_args_src}" _args_index)
        if(EXISTS "${_args_tool}")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_args_tool}")
            if(_args_index GREATER_EQUAL 0)
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_args_src}")
                set(_args_out "${CMAKE_CURRENT_BINARY_DIR}/generated_spu/args195_img224.c")
                gt6_stage_dma195("${_args_src}" "${_args_out}" "${_args_tool}" _args_ready)
                if(_args_ready)
                    list(REMOVE_AT JOBMOD_LIFTED ${_args_index})
                    list(INSERT JOBMOD_LIFTED ${_args_index} "${_args_out}")
                    set_property(SOURCE "${_args_out}" APPEND PROPERTY INCLUDE_DIRECTORIES "${_args_dir}" "${GT6_SRC_DIR}")
                endif()
            endif()
        endif()
        set(_upper_dir "${CMAKE_CURRENT_SOURCE_DIR}/spu_jobs/jobmod_9039b3cc346b_e0030")
        set(_upper_src "${_upper_dir}/spu_recomp.c")
        set(_upper_out "${CMAKE_CURRENT_BINARY_DIR}/generated_spu/upper188_img249.c")
        list(FIND JOBMOD_LIFTED "${_upper_src}" _upper_index)
        if(_upper_index GREATER_EQUAL 0)
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_upper_src}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/prepare_body_0192.py"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/prepare_spuprod_0194.py"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/prepare_dispatch_0205.py"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/prepare_pipeline_0204.py"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/prepare_lead_0208.py"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/prepare_producer_0209.py"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/prepare_pipe_0210.py")
            gt6_stage_upper188("${_upper_src}" "${_upper_out}" _upper_ready)
            if(_upper_ready)
                set(_fused "${CMAKE_CURRENT_BINARY_DIR}/generated_spu/args195_img249.c")
                gt6_stage_dma195("${_upper_out}" "${_fused}" "${_args_tool}" _fused_ready)
                if(_fused_ready)
                    set(_upper_out "${_fused}")
                endif()
                list(REMOVE_AT JOBMOD_LIFTED ${_upper_index})
                list(INSERT JOBMOD_LIFTED ${_upper_index} "${_upper_out}")
                message(STATUS "0188 upper producer available (img249)")
            else()
                message(STATUS "0188 upper producer disabled (lift changed)")
            endif()
        endif()
        set(_copy_dir "${CMAKE_CURRENT_SOURCE_DIR}/spu_jobs/jobmod_44ed3fe39dae_e0030")
        set(_copy_src "${_copy_dir}/spu_recomp.c")
        set(_copy_out "${CMAKE_CURRENT_BINARY_DIR}/generated_spu/copy190_img236.c")
        list(FIND JOBMOD_LIFTED "${_copy_src}" _copy_index)
        if(_copy_index GREATER_EQUAL 0)
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_copy_src}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/prepare_img236_0194.py"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/prepare_img236_0209.py")
            gt6_stage_img236_0190("${_copy_src}" "${_copy_out}" _copy_ready)
            if(_copy_ready)
                set(_fused "${CMAKE_CURRENT_BINARY_DIR}/generated_spu/args195_img236.c")
                gt6_stage_dma195("${_copy_out}" "${_fused}" "${_args_tool}" _fused_ready)
                if(_fused_ready)
                    set(_copy_out "${_fused}")
                endif()
                list(REMOVE_AT JOBMOD_LIFTED ${_copy_index})
                list(INSERT JOBMOD_LIFTED ${_copy_index} "${_copy_out}")
                set_property(SOURCE "${_copy_out}" APPEND PROPERTY INCLUDE_DIRECTORIES "${_copy_dir}" "${GT6_SRC_DIR}")
            endif()
        endif()
        # [GT6 0234] Track A: build-time whole-job SPU CFG fusion, local-register promotion & direct-LS.
        # Runs after 0188..0210 and 0195 staging; untouched SPU regions are promoted while native-hooked
        # blocks are auto-skipped. Zero game code committed to Git; GT6_SPU_PROMOTE_0234=0 rolls back at runtime.
        option(GT6_SPU_PROMOTE_0234_BUILD "Stage register-promoted SPU job modules at build time" ON)
        set(_p234_inc_pairs "")
        set(_p234_tool "${CMAKE_CURRENT_SOURCE_DIR}/tools/gt6_spu_inline_lift.py")
        if(GT6_SPU_PROMOTE_0234_BUILD AND EXISTS "${_p234_tool}")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_p234_tool}")
            if(NOT Python3_EXECUTABLE)
                find_package(Python3 COMPONENTS Interpreter REQUIRED)
            endif()
            file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated_spu")
            set(_p234_manifest_items "")
            set(_p234_new_list "")
            foreach(_jm_src IN LISTS JOBMOD_LIFTED)
                if(_jm_src STREQUAL "${_args_out}" AND _args_ready)
                    set(_jm_mod "jobmod_a8dec1c06729_e0030")
                    set(_jm_dir "${_args_dir}")
                    set(_jm_tag "args")
                elseif(_jm_src STREQUAL "${_upper_out}" AND _upper_ready)
                    set(_jm_mod "jobmod_9039b3cc346b_e0030")
                    set(_jm_dir "${_upper_dir}")
                    set(_jm_tag "upper")
                elseif(_jm_src STREQUAL "${_copy_out}" AND _copy_ready)
                    set(_jm_mod "jobmod_44ed3fe39dae_e0030")
                    set(_jm_dir "${_copy_dir}")
                    set(_jm_tag "copy")
                else()
                    get_filename_component(_jm_dir "${_jm_src}" DIRECTORY)
                    get_filename_component(_jm_mod "${_jm_dir}" NAME)
                    set(_jm_tag "raw")
                endif()
                set(_jm_out "${CMAKE_CURRENT_BINARY_DIR}/generated_spu/promote234_${_jm_mod}.c")
                string(JSON _item SET "{}" src "\"${_jm_src}\"")
                string(JSON _item SET "${_item}" out "\"${_jm_out}\"")
                list(APPEND _p234_manifest_items "${_item}")
                list(APPEND _p234_new_list "${_jm_out}")
                list(APPEND _p234_inc_pairs "${_jm_out}|${_jm_dir}")
                if(_jm_tag STREQUAL "args")
                    set(_p234_args_out "${_jm_out}")
                elseif(_jm_tag STREQUAL "upper")
                    set(_p234_upper_out "${_jm_out}")
                elseif(_jm_tag STREQUAL "copy")
                    set(_p234_copy_out "${_jm_out}")
                endif()
            endforeach()
            string(JOIN ",\n" _p234_json_body ${_p234_manifest_items})
            set(_p234_manifest "${CMAKE_CURRENT_BINARY_DIR}/generated_spu/promote234_manifest.json")
            file(WRITE "${_p234_manifest}" "[\n${_p234_json_body}\n]\n")
            execute_process(
                COMMAND "${Python3_EXECUTABLE}" -B "${_p234_tool}" --batch-manifest "${_p234_manifest}"
                RESULT_VARIABLE _p234_rc
                OUTPUT_VARIABLE _p234_stdout
                ERROR_VARIABLE _p234_stderr
                ENCODING UTF-8)
            if(_p234_rc EQUAL 0)
                set(JOBMOD_LIFTED ${_p234_new_list})
                if(DEFINED _p234_args_out)
                    set(_args_out "${_p234_args_out}")
                endif()
                if(DEFINED _p234_upper_out)
                    set(_upper_out "${_p234_upper_out}")
                endif()
                if(DEFINED _p234_copy_out)
                    set(_copy_out "${_p234_copy_out}")
                endif()
                string(STRIP "${_p234_stdout}" _p234_stdout)
                message(STATUS "0234 SPU inline lift: ${_p234_stdout}")
            else()
                message(WARNING "0234 SPU inline lift failed (rc=${_p234_rc}): ${_p234_stderr}; falling back to unpromoted modules")
                set(_p234_inc_pairs "")
            endif()
        endif()
        list(LENGTH JOBMOD_LIFTED JOBMOD_COUNT)
        message(STATUS "Lifted SPU jobs: ${JOBMOD_COUNT} module(s)")
        list(APPEND SPU_SOURCES ${JOBMOD_LIFTED} "${CMAKE_CURRENT_SOURCE_DIR}/spu_jobs/jobmods_register.c")
        # [GT6 0168] the car vertex job's cull + pack (module 9039b3cc346b, 0x13D20) as native code; the lifted
        # function calls it first (tools/native_cull_hook.py puts that call in). On by default; GT6_NATIVE_CULL=0 off,
        # GT6_AB=cull for an in-run A/B.
        list(APPEND GT6_NATIVE_SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_cull.c")
        list(APPEND GT6_NATIVE_SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_smoothmesh.c")
        # [GT6 0171] the job CRT's local-store fill (0x4124 of every module) as one memset; tools/native_fill_hook.py
        # puts the call in. GT6_NATIVE_FILL=1 / GT6_AB=fill.
        list(APPEND GT6_NATIVE_SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_fill.c")
        # [GT6 0174] / [GT6 0179] module a8dec1's vertex loop (0x6750) fused into one function by tools/native_a8dec1_hook.py
        # (generated into the lifted module from its own code; the live-lane form by tools/spu_lanes.py); gt6_native_a8dec1.c
        # decides when it may run. On by default; GT6_NATIVE_A8DEC1=0 off, GT6_AB=a8dec1.
        list(APPEND GT6_NATIVE_SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_a8dec1.c")
        # [GT6 0210] the curve step loop of graphics job module eb5784355e56 (0x4958, the largest graphics site of exact
        # float fix-ups, [GT6 0180]) as native code; tools/native_eb57_hook.py puts the call in. On by default;
        # GT6_NATIVE_EB57=0 off.
        list(APPEND GT6_NATIVE_SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_eb57_4958.c")
    endif()
    # The job manager itself (the WWS job manager policy module all eight PDI workloads run): its body lifted by
    # tools/lift_policy_module.py into spu_policy/ - a directory of its own, so adding or re-lifting it compiles two
    # files and leaves the 56 job modules alone. GT6_PM_LIFT=0 at run time leaves it to the interpreter;
    # PORT_ENABLE_POLICY_LIFT=OFF leaves it out of the build.
    option(PORT_ENABLE_POLICY_LIFT "Compile and register the lifted job manager policy module in spu_policy/" ON)
    file(GLOB POLICY_LIFTED CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/spu_policy/*/spu_recomp.c")
    if(PORT_ENABLE_POLICY_LIFT AND POLICY_LIFTED AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/spu_policy/policy_register.c")
        message(STATUS "Lifted SPU policy module: yes")
        list(APPEND SPU_SOURCES ${POLICY_LIFTED} "${CMAKE_CURRENT_SOURCE_DIR}/spu_policy/policy_register.c")
        # [GT6 0138] The SPURS system service module (firmware libsre; what an SPU runs when it has no workload, and
        # between workloads), lifted by tools/lift_sysservice_module.py into spu_policy/gt6_sysrv (the glob above has
        # its source). GT6_SYSRV_LIFT=0 at run time leaves it to the interpreter.
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/spu_policy/sysrv_register.c")
            message(STATUS "Lifted SPURS system service module: yes")
            list(APPEND SPU_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/spu_policy/sysrv_register.c")
        endif()
    endif()
    # SGX audio codec and DSP jobs, generated only for observed LS load addresses.
    # Runtime byte verification keeps unknown/replaced code in the interpreter.
    # GT6_AUDIO_LIFT=0 supplies the same-binary A/B path.
    option(PORT_ENABLE_AUDIO_LIFT "Compile and register lifted SGX audio jobs" ON)
    file(GLOB AUDIO_LIFTED CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/spu_audio/*/spu_recomp.c")
    list(FILTER AUDIO_LIFTED EXCLUDE REGEX "/gt6_audio_pm/")
    if(PORT_ENABLE_AUDIO_LIFT AND AUDIO_LIFTED AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/spu_audio/audio_register.c")
        list(LENGTH AUDIO_LIFTED AUDIO_LIFTED_COUNT)
        message(STATUS "Lifted SGX audio: ${AUDIO_LIFTED_COUNT} load variants")
        list(APPEND SPU_SOURCES ${AUDIO_LIFTED}
            "${CMAKE_CURRENT_SOURCE_DIR}/spu_audio/audio_register.c"
            "${CMAKE_CURRENT_SOURCE_DIR}/spu_audio/audio_isa.c")
        # [GT6 0198] the engine-sound biquad (socisynth leaf 0x9318) as native code; tools/native_aud9318_hook.py puts the
        # call at the top of the leaf's dispatcher. On by default; GT6_NATIVE_AUD9318=0 off.
        list(APPEND GT6_NATIVE_SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_aud9318.c")
        # [GT6 0199] the sound-filter biquad (socefilter leaf 0x12DC0) the same way; tools/native_aud12dc0_hook.py.
        # On by default; GT6_NATIVE_AUD12DC0=0 off.
        list(APPEND GT6_NATIVE_SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_aud12dc0.c")
        # [GT6 0200] the distortion level loop (socepdidist 0x19CE4) the same way; tools/native_aud19ce4_hook.py.
        # On by default; GT6_NATIVE_AUD19CE4=0 off.
        list(APPEND GT6_NATIVE_SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_aud19ce4.c")
        # [GT6 0201] the voice-record packer loop (socisynth 0xB468 / 0xB4D0) as native code; tools/native_audb468_hook.py
        # puts the call at the end of the dispatcher 0xB3E0. On by default; GT6_NATIVE_AUDB468=0 off.
        list(APPEND GT6_NATIVE_SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_audb468.c")
        # [GT6 0202] the second engine-sound biquad (socisynth leaf 0x9878) the same way as 0x9318; tools/native_aud9878_hook.py.
        # On by default; GT6_NATIVE_AUD9878=0 off.
        list(APPEND GT6_NATIVE_SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_aud9878.c")
        # [GT6 0203] the equaliser block loop (socepdideq 0x5670 in 04c00, 0x1CE70 in its twin 1c400) as native code;
        # tools/native_audeq5670_hook.py puts the call behind the loop label of both modules. On by default; GT6_NATIVE_AUDEQ5670=0 off.
        list(APPEND GT6_NATIVE_SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_audeq5670.c")
        # [GT6 0204] the engine-sound voice-decode output stage (socisynth leaf 0x6A80) the same way as 0x9878; tools/native_aud6a80_hook.py.
        # On by default; GT6_NATIVE_AUD6A80=0 off.
        list(APPEND GT6_NATIVE_SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_aud6a80.c")
        # [GT6 0205] the engine-sound voice decode (socisynth leaf 0x6500), first half of the same loop; tools/native_aud6500_hook.py.
        # On by default; GT6_NATIVE_AUD6500=0 off.
        list(APPEND GT6_NATIVE_SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_aud6500.c")
        # [GT6 0217] the distortion matrix-vector leaf (socepdidist 0x19598), the tap loop that feeds 0x195CC; tools/native_auddist19598_hook.py.
        # On by default; GT6_NATIVE_AUDDIST=0 off. (gt6_native_audtverb8320.c, the reverb 0x8320, is kept out: about 2x only, [GT6 0216].)
        list(APPEND GT6_NATIVE_SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_auddist19598.c")
        # [GT6 0222] the engine-sound resampler (socisynth leaf 0x90C4: interpolating 8-tap, 256 samples) as native code; tools/native_aud90c4_hook.py.
        # On by default; GT6_NATIVE_AUD90C4=0 off.
        list(APPEND GT6_NATIVE_SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_aud90c4.c")
    endif()
    # The audio JobChain policy is independent of the 33 codec/DSP load variants.
    # GT6_AUDIO_PM_LIFT=0 disables it at runtime for the same-binary control.
    option(PORT_ENABLE_AUDIO_PM_LIFT "Compile the verified SGX JobChain policy" ON)
    if(PORT_ENABLE_AUDIO_PM_LIFT AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/spu_audio/audio_pm_register.c")
        list(APPEND SPU_SOURCES
            "${CMAKE_CURRENT_SOURCE_DIR}/spu_audio/gt6_audio_pm/spu_recomp.c"
            "${CMAKE_CURRENT_SOURCE_DIR}/spu_audio/audio_pm_register.c"
            "${CMAKE_CURRENT_SOURCE_DIR}/spu_audio/audio_pm_kernel.c")
    endif()
elseif(PORT_ENABLE_SPU)
    file(GLOB SPU_LIFTED CONFIGURE_DEPENDS "${SPU_DIR}/*/spu_recomp.c")
    if(SPU_LIFTED)
        list(LENGTH SPU_LIFTED SPU_IMAGE_COUNT)
        message(STATUS "Lifted SPU:      ${SPU_IMAGE_COUNT} image(s)")
        # The musttail indirect-branch fast path. Excluded from the runtime
        # library on purpose (see the SDK root CMakeLists): it must be built
        # here, by clang, or the tail call degrades to a plain call and a guest
        # loop that branches indirectly walks the thread stack off its guard
        # page a few thousand iterations in.
        list(APPEND SPU_SOURCES ${SPU_LIFTED}
             "${PS3RECOMP_DIR}/runtime/spu/spu_dispatch_mt.c")
        # Generated beside the lift; each is present only once its generator
        # has been run, so each is included only if it is actually here.
        foreach(gen IN ITEMS spu_workloads.c jobmods_register.c taskset_policy_bytes.c)
            if(EXISTS "${SPU_DIR}/${gen}")
                list(APPEND SPU_SOURCES "${SPU_DIR}/${gen}")
            else()
                message(STATUS "  (no ${gen} -- not registered)")
            endif()
        endforeach()
    else()
        message(STATUS "Lifted SPU:      none found in ${SPU_DIR}")
    endif()
endif()

# ---------------------------------------------------------------------------
# Lifted firmware PRX modules (LLE). Each was relocated at a fixed
# base (libsre 0x30000000; lifted for the Sakatsuku port, FW 4.93) and lifted with
# its own symbol prefix. stubs.cpp loads the images through runtime/prx/prx_loader
# and the import dispatcher then resolves cellSpurs/cellSync/cellSpursJq into them.
# ---------------------------------------------------------------------------
file(GLOB PRX_LIFTED_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/prx_src/*/ppu_recomp_*.cpp")
file(GLOB PRX_EXPORT_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/prx_src/*/*_exports.c")
# The generated export tables include "prx_loader.h" bare; scope that include
# dir to them so the huge lifted TUs' command lines (and objects) stay unchanged.
set_source_files_properties(${PRX_EXPORT_SOURCES} PROPERTIES
    INCLUDE_DIRECTORIES "${PS3RECOMP_DIR}/runtime/prx")
set(PRX_SOURCES ${PRX_LIFTED_SOURCES} ${PRX_EXPORT_SOURCES}
    "${PS3RECOMP_DIR}/runtime/prx/prx_loader.c")
message(STATUS "Lifted PRX:      ${PRX_LIFTED_SOURCES}")

# The trainer inside the game (F2 menu, 2026-11-18): gt6_menu_engine.cpp is the external trainer's logic on a thread
# of the game, gt6_menu_ui.cpp its menu with Dear ImGui 1.92.7 (MIT, third_party/imgui, copied from the Sakatsuku
# port) drawn by the live renderer. The ImGui include directory is scoped to these sources (see the SPU note below:
# a target-wide include would rebuild every lifted TU).
set(GT6_MENU_SOURCES
    "${GT6_SRC_DIR}/gt6_menu_ui.cpp"
    third_party/imgui/imgui.cpp
    third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp
    third_party/imgui/imgui_widgets.cpp
    third_party/imgui/backends/imgui_impl_dx12.cpp)
set_source_files_properties(${GT6_MENU_SOURCES} PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")

# BEGIN OWNER_TRACE_0190
# Keep recompiled PPU sources immutable on disk. Fail closed on changed file
# hashes or non-unique insertion anchors; compile only build-local staged copies.
function(gt6_stage_owner_trace_ppu_0190 input output expected_sha kind result)
    set(${result} FALSE PARENT_SCOPE)
    if(NOT EXISTS "${input}")
        return()
    endif()
    file(SHA256 "${input}" digest)
    string(REPLACE "," ";" _expected_list "${expected_sha}")
    list(FIND _expected_list "${digest}" _sha_match)
    if(_sha_match LESS 0)
        return()
    endif()
    file(READ "${input}" body)
    set(inc_anchor "#include \"ppu_recomp.h\"")
    string(FIND "${body}" "${inc_anchor}" ipos)
    string(FIND "${body}" "${inc_anchor}" irev REVERSE)
    if(ipos LESS 0 OR NOT ipos EQUAL irev)
        return()
    endif()
    string(REPLACE "${inc_anchor}" "${inc_anchor}\n#include \"gt6_ppu_hooks_0190.h\"" staged "${body}")
    if(kind STREQUAL "011")
        set(a1 "void func_003EAAD8(ppu_context* ctx) {\n    PPU_MM_SNAP")
        set(a2 "void func_003ECA1C(ppu_context* ctx) {\n    PPU_MM_SNAP")
        set(a3 "void func_003EE290(ppu_context* ctx) {\n    PPU_MM_SNAP")
        string(FIND "${staged}" "${a1}" p1)
        string(FIND "${staged}" "${a1}" r1 REVERSE)
        string(FIND "${staged}" "${a2}" p2)
        string(FIND "${staged}" "${a2}" r2 REVERSE)
        string(FIND "${staged}" "${a3}" p3)
        string(FIND "${staged}" "${a3}" r3 REVERSE)
        if(p1 LESS 0 OR NOT p1 EQUAL r1 OR p2 LESS 0 OR NOT p2 EQUAL r2 OR p3 LESS 0 OR NOT p3 EQUAL r3)
            return()
        endif()
        string(REPLACE "${a1}" "${a1}\n        Gt6CarSubmitGuard190 _gt6_car_guard190((uint32_t)ctx->gpr[3], (uint32_t)ctx->gpr[4], 0u);" staged "${staged}")
        string(REPLACE "${a2}" "${a2}\n        Gt6CarSubmitGuard190 _gt6_car_guard190((uint32_t)ctx->gpr[3], (uint32_t)ctx->gpr[4], 1u);" staged "${staged}")
        string(REPLACE "${a3}" "${a3}\n        Gt6CarSubmitGuard190 _gt6_car_guard190((uint32_t)ctx->gpr[3], (uint32_t)ctx->gpr[4], 0u);" staged "${staged}")
    elseif(kind STREQUAL "026")
        set(a1 "        ctx->lr = 0x008EB404; func_008EB160(ctx); DRAIN_TRAMPOLINE(ctx);")
        string(FIND "${staged}" "${a1}" p1)
        string(FIND "${staged}" "${a1}" r1 REVERSE)
        if(p1 LESS 0 OR NOT p1 EQUAL r1)
            return()
        endif()
        string(REPLACE "${a1}" "        gt6_owner190_ppu_modelset_submit(ctx);\n${a1}" staged "${staged}")
    elseif(kind STREQUAL "036")
        set(a1 "        ctx->lr = 0x00C2F9EC; func_00C41C70(ctx); DRAIN_TRAMPOLINE(ctx);\n        { int64_t a = (int32_t)ctx->gpr[31]; int64_t b = (int64_t)0; uint32_t cr_val = ((a < b) ? 8 : (a > b) ? 4 : 2) | ((ctx->xer >> 31) & 1u); ctx->cr = (ctx->cr & ~(0xFu << 0)) | (cr_val << 0); }\n        vm_write32(ctx->gpr[29] + 0xC, ctx->gpr[3]);")
        string(FIND "${staged}" "${a1}" p1)
        string(FIND "${staged}" "${a1}" r1 REVERSE)
        if(p1 LESS 0 OR NOT p1 EQUAL r1)
            return()
        endif()
        string(REPLACE "${a1}" "${a1}\n        gt6_owner190_ppu_j_complete(ctx);" staged "${staged}")
    else()
        return()
    endif()
    string(SHA256 wanted "${staged}")
    set(old "")
    if(EXISTS "${output}")
        file(SHA256 "${output}" old)
    endif()
    if(NOT old STREQUAL wanted)
        file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated_ppu")
        file(WRITE "${output}" "${staged}")
    endif()
    set(${result} TRUE PARENT_SCOPE)
endfunction()

set(_owner190_ppu_ok 0)
include("${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/request_0206.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/publish_0207.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/head_0208.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/arena_0207.cmake")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${RECOMP_DIR}/ppu_recomp_058.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${RECOMP_DIR}/ppu_recomp_057.cpp")
foreach(_spec IN ITEMS
    "011|ppu_recomp_011.cpp|2ec14483c9c5bbd8d1549f2f7df38598558d8d4728a6915740b0bbafdc2c959e,30eb19586fe5419a9482b7679bd12e570be8008a0d808186c0b8b11d5a9411f3"
    "026|ppu_recomp_026.cpp|4cc54af508764d2b4f01bf11aa5cde09dc463359af67904e5878b297c4828c20,cf3d0638e668169be5abc796c987230caa7b67800dd82985992a89ed5ed8ae61"
    "036|ppu_recomp_036.cpp|f42f182a59c4a7ce76dc3247ddd4133e71c90cddcdc4d8592ae7bb7830cdcc00")
    string(REPLACE "|" ";" _parts "${_spec}")
    list(GET _parts 0 _kind)
    list(GET _parts 1 _fname)
    list(GET _parts 2 _sha)
    set(_ppu_in "${RECOMP_DIR}/${_fname}")
    set(_ppu_out "${CMAKE_CURRENT_BINARY_DIR}/generated_ppu/owner190_${_fname}")
    list(FIND RECOMP_SOURCES "${_ppu_in}" _ppu_idx)
    if(_ppu_idx GREATER_EQUAL 0)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_ppu_in}")
        gt6_stage_owner_trace_ppu_0190("${_ppu_in}" "${_ppu_out}" "${_sha}" "${_kind}" _ppu_ready)
        if(_ppu_ready)
            if(_kind STREQUAL "026" OR _kind STREQUAL "036")
                set(_diag206 "${CMAKE_CURRENT_BINARY_DIR}/generated_ppu/producer206_${_fname}")
                gt6_stage_request206("${_ppu_out}" "${_diag206}" "${_kind}" _diag206_ok "${RECOMP_DIR}/ppu_recomp_057.cpp")
                if(_diag206_ok)
                    set(_ppu_out "${_diag206}")
                    set(_arena207 "${CMAKE_CURRENT_BINARY_DIR}/generated_ppu/arena207_${_fname}")
                    gt6_stage_arena207("${_diag206}" "${RECOMP_DIR}/ppu_recomp_058.cpp" "${_arena207}" _arena207_ok)
                    if(_arena207_ok)
                        set(_ppu_out "${_arena207}")
                    else()
                        message(STATUS "0207 producer arena unavailable for ${_kind}, keeping producer206")
                    endif()
                else()
                    message(STATUS "0206 producer probe ${_kind} unavailable, keeping owner190")
                endif()
            endif()
            list(REMOVE_AT RECOMP_SOURCES ${_ppu_idx})
            list(INSERT RECOMP_SOURCES ${_ppu_idx} "${_ppu_out}")
            set_property(SOURCE "${_ppu_out}" APPEND PROPERTY INCLUDE_DIRECTORIES "${RECOMP_DIR}" "${GT6_SRC_DIR}")
            math(EXPR _owner190_ppu_ok "${_owner190_ppu_ok} + 1")
        else()
            message(FATAL_ERROR "0190 owner-trace PPU staging failed for ${_ppu_in} (hash or anchor mismatch)")
        endif()
    endif()
endforeach()
message(STATUS "0190 owner-trace PPU staged: ${_owner190_ppu_ok}/3")
# END OWNER_TRACE_0190

# BEGIN REQUEST_0203
# Only transform a known lift, in the build directory. Preserve its first
# probe, lwsync, reservation retry, stdcx, ready-count call and return.
function(gt6_stage_request203 input output result)
    set(${result} FALSE PARENT_SCOPE)
    if(NOT EXISTS "${input}")
        return()
    endif()
    file(SHA256 "${input}" digest)
    if(NOT digest STREQUAL "d71e2d4f97a5f4562bfcc534f4f656da0e132080b4b57aacb129d8052360347e")
        return()
    endif()
    file(READ "${input}" body)
    set(entry "void func_00B32998(ppu_context* ctx) {")
    set(probe "        if ((!((ctx->cr >> 1) & 1))) goto loc_00B329B8;")
    set(retry "        if (((ctx->cr >> 1) & 1)) goto loc_00B329CC;")
    foreach(anchor IN ITEMS entry probe retry)
        string(FIND "${body}" "${${anchor}}" pos)
        string(FIND "${body}" "${${anchor}}" rev REVERSE)
        if(pos LESS 0 OR NOT pos EQUAL rev)
            return()
        endif()
    endforeach()
    set(replacement [=[        if (!((ctx->cr >> 1) & 1)) {
            const int edge203 = gt6_req_scan203(ctx, _mm);
            if (edge203 == GT6_REQ_OLD203) goto loc_00B329B8;
            if (edge203 == GT6_REQ_READ203) goto loc_00B329CC;
            ++_scans203;
        }]=])
    string(FIND "${body}" "${entry}" start)
    string(SUBSTRING "${body}" ${start} -1 suffix)
    string(FIND "${suffix}" "\n}" end)
    if(end LESS 0)
        return()
    endif()
    string(SUBSTRING "${suffix}" 0 ${end} original)
    string(REPLACE "${entry}" "#include \"gt6_request_0203.h\"\n${entry}\n    const uint32_t _start203=(uint32_t)ctx->gpr[5];\n    uint64_t _retries203=0, _scans203=0;" staged "${original}")
    string(REPLACE "${probe}" "${replacement}" staged "${staged}")
    string(REPLACE "${retry}" "        if (((ctx->cr >> 1) & 1)) { ++_retries203; goto loc_00B329CC; }" staged "${staged}")
    string(REPLACE "        return;" "        gt6_req_note203(ctx->lr, (uint32_t)ctx->gpr[3]-_start203, _retries203, _scans203);\n        return;" staged "${staged}")
    string(REPLACE "${original}" "${staged}" body "${body}")
    string(SHA256 changed "${body}")
    set(old "")
    if(EXISTS "${output}")
        file(SHA256 "${output}" old)
    endif()
    if(NOT old STREQUAL changed)
        get_filename_component(dst "${output}" DIRECTORY)
        file(MAKE_DIRECTORY "${dst}")
        file(WRITE "${output}" "${body}")
    endif()
    set(${result} TRUE PARENT_SCOPE)
endfunction()
# END REQUEST_0203

include("${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/request_0204.cmake")
set(_req203_in "${RECOMP_DIR}/ppu_recomp_033.cpp")
set(_req203_out "${CMAKE_CURRENT_BINARY_DIR}/generated_ppu/request203_033.cpp")
list(FIND RECOMP_SOURCES "${_req203_in}" _req203_idx)
if(_req203_idx GREATER_EQUAL 0)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_req203_in}")
    gt6_stage_request203("${_req203_in}" "${_req203_out}" _req203_ok)
    if(_req203_ok)
        set(_ready204_in "${RECOMP_DIR}/ppu_recomp_057.cpp")
        set(_ready204_out "${CMAKE_CURRENT_BINARY_DIR}/generated_ppu/ready204_033.cpp")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_ready204_in}")
        gt6_stage_ready204("${_req203_out}" "${_ready204_in}" "${_ready204_out}" _ready204_ok)
        if(_ready204_ok)
            set(_req203_out "${_ready204_out}")
            set(_diag206 "${CMAKE_CURRENT_BINARY_DIR}/generated_ppu/producer206_033.cpp")
            gt6_stage_request206("${_req203_out}" "${_diag206}" "033" _diag206_ok)
            if(_diag206_ok)
                set(_req203_out "${_diag206}")
                set(_publish207 "${CMAKE_CURRENT_BINARY_DIR}/generated_ppu/publish207_033.cpp")
                gt6_stage_publish207("${_diag206}" "${_publish207}" _publish207_ok)
                if(_publish207_ok)
                    set(_req203_out "${_publish207}")
                    set(_head208 "${CMAKE_CURRENT_BINARY_DIR}/generated_ppu/head208_033.cpp")
                    gt6_stage_head208("${_publish207}" "${_head208}" _head208_ok)
                    if(_head208_ok)
                        set(_req203_out "${_head208}")
                    else()
                        message(STATUS "0208 first-slot specialization unavailable, keeping publish207")
                    endif()
                else()
                    message(STATUS "0207 queue walk unavailable, keeping producer206")
                endif()
            else()
                message(STATUS "0206 queue probe unavailable, keeping ready204")
            endif()
        endif()
        list(REMOVE_AT RECOMP_SOURCES ${_req203_idx})
        list(INSERT RECOMP_SOURCES ${_req203_idx} "${_req203_out}")
        set_property(SOURCE "${_req203_out}" APPEND PROPERTY INCLUDE_DIRECTORIES "${RECOMP_DIR}" "${GT6_SRC_DIR}")
        message(STATUS "0203 verified SPU request scan staged")
    else()
        message(STATUS "0203 unrecognized PPU lift, using stock queue scan")
    endif()
endif()

set(SPU_LIFTED_CORE_SOURCES ${SPU_SOURCES})
set(SPU_SOURCES ${SPU_LIFTED_CORE_SOURCES} ${GT6_NATIVE_SPU_SOURCES})

# Fast PGO / edition rebuild controls:
# - Separate lifted PPU (60% of build CPU) and lifted SPU (27% of build CPU) into
#   static archives linked with /WHOLEARCHIVE so static constructors are preserved.
# - Optional prebuilt archive paths let Public or incremental builds skip rebuilding
#   unchanged lifted TUs completely (ignored when GT6_PGO=GEN for safety).
set(GT6_PREBUILT_PPU_LIB "" CACHE FILEPATH "Optional prebuilt gt6_lifted_ppu.lib to skip compiling lifted PPU TUs")
set(GT6_PREBUILT_SPU_LIB "" CACHE FILEPATH "Optional prebuilt gt6_lifted_spu.lib to skip compiling lifted SPU TUs")
set(GT6_PGO_LIFTED_DATA "" CACHE FILEPATH "Optional separate PGO .profdata for lifted PPU/SPU core libraries (defaults to GT6_PGO_DATA)")
set(GT6_LINK_THREADS "0" CACHE STRING "Optional lld-link /threads:<N> cap (0 = linker default)")

set(_gt6_use_prebuilt_ppu FALSE)
set(_gt6_use_prebuilt_spu FALSE)
if(NOT GT6_PGO STREQUAL "GEN")
    if(GT6_PREBUILT_PPU_LIB AND EXISTS "${GT6_PREBUILT_PPU_LIB}")
        set(_gt6_use_prebuilt_ppu TRUE)
    endif()
    if(GT6_PREBUILT_SPU_LIB AND EXISTS "${GT6_PREBUILT_SPU_LIB}")
        set(_gt6_use_prebuilt_spu TRUE)
    endif()
endif()

set(_gt6_lifted_targets "")
if(NOT _gt6_use_prebuilt_ppu)
    # BEGIN OFFLINE_DRIVER_NAME_0227
    # Stage only the three display getters. Keep the lifted originals, all
    # other users of the string constructor and the network checks intact.
    function(gt6_stage_driver_name chunk getter lr player)
        set(input "${RECOMP_DIR}/ppu_recomp_${chunk}.cpp")
        set(output "${CMAKE_CURRENT_BINARY_DIR}/generated_ppu/driver227_${chunk}.cpp")
        list(FIND RECOMP_SOURCES "${input}" idx)
        if(idx LESS 0)
            message(FATAL_ERROR "Missing driver name source: ${input}")
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${input}")
        file(READ "${input}" body)
        set(inc "#include \"ppu_recomp.h\"")
        set(call "ctx->lr = 0x${lr}; func_00A219C4(ctx); DRAIN_TRAMPOLINE(ctx);")
        string(FIND "${body}" "${inc}" header)
        string(FIND "${body}" "void func_${getter}(ppu_context* ctx) {" start)
        string(FIND "${body}" "${call}" pos)
        string(FIND "${body}" "${call}" last REVERSE)
        if(header LESS 0 OR start LESS header OR pos LESS start OR NOT pos EQUAL last)
            message(FATAL_ERROR "Driver name getter or copy changed in ${input}")
        endif()
        math(EXPR span "${pos} - ${start}")
        string(SUBSTRING "${body}" ${start} ${span} prefix)
        string(FIND "${prefix}" "\n}" end)
        if(NOT end EQUAL -1)
            message(FATAL_ERROR "Copy at ${lr} outside driver getter ${getter}")
        endif()
        string(REPLACE "${inc}" "${inc}\nextern \"C\" bool gt6_begin_driver_name(ppu_context*, bool);" body "${body}")
        string(REPLACE "${call}" "{
            const uint64_t savedSp = ctx->gpr[1];
            const bool changed = gt6_begin_driver_name(ctx, ${player});
            ${call}
            if (changed) ctx->gpr[1] = savedSp;
        }" body "${body}")
        # Write the lifted text verbatim, including its existing final newline.
        string(SHA256 wanted "${body}")
        set(old "")
        if(EXISTS "${output}")
            file(SHA256 "${output}" old)
        endif()
        if(NOT old STREQUAL wanted)
            file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated_ppu")
            file(WRITE "${output}" "${body}")
        endif()
        list(REMOVE_AT RECOMP_SOURCES ${idx})
        list(INSERT RECOMP_SOURCES ${idx} "${output}")
        set_property(SOURCE "${output}" APPEND PROPERTY INCLUDE_DIRECTORIES "${RECOMP_DIR}" "${GT6_SRC_DIR}")
        set(RECOMP_SOURCES "${RECOMP_SOURCES}" PARENT_SCOPE)
    endfunction()
    gt6_stage_driver_name(002 000BFEE8 000C0078 false) # getDriverDisplayName
    gt6_stage_driver_name(004 00198998 00198AD0 false) # MCarDriverParameter.display_name
    gt6_stage_driver_name(029 00A00250 00A002F0 true)  # getPlayerName
    # END OFFLINE_DRIVER_NAME_0227
    # BEGIN PHOTO_CAPTURE_0230
    # Stage the lifted copy only. Hook PhotoCapture tile render, stitch, and
    # capture lifecycle (enter/leave/abort-dtors), not the camera menu.
    function(_gt6_photo_hook body_var fn anchor hook)
        set(_b "${${body_var}}")
        string(FIND "${_b}" "void func_${fn}(ppu_context* ctx) {" fstart)
        string(FIND "${_b}" "${anchor}" apos)
        string(FIND "${_b}" "${anchor}" alast REVERSE)
        if(fstart LESS 0 OR apos LESS fstart OR NOT alast EQUAL apos)
            message(FATAL_ERROR "PhotoCapture anchor missing or non-unique in func_${fn}")
        endif()
        math(EXPR aspan "${apos} - ${fstart}")
        if(aspan GREATER 0)
            string(SUBSTRING "${_b}" ${fstart} ${aspan} fprefix)
            string(FIND "${fprefix}" "\n}" fend)
            if(NOT fend EQUAL -1)
                message(FATAL_ERROR "PhotoCapture anchor escaped func_${fn}")
            endif()
        endif()
        string(REPLACE "${anchor}" "${anchor}\n${hook}" _b "${_b}")
        set(${body_var} "${_b}" PARENT_SCOPE)
    endfunction()

    function(gt6_stage_photo230 input output)
        file(READ "${input}" body)
        set(inc "#include \"ppu_recomp.h\"")
        string(FIND "${body}" "${inc}" header)
        if(header LESS 0)
            message(FATAL_ERROR "PhotoCapture header not found in ${input}")
        endif()
        string(REPLACE "${inc}" "${inc}\nextern \"C\" void rsx_live_draw_photo_tile230(void);\nextern \"C\" void rsx_live_draw_photo_state231(int enter);" body "${body}")
        set(site86 "loc_00EC874C:")
        string(FIND "${body}" "void func_00EC86D8(ppu_context* ctx) {" start86)
        string(FIND "${body}" "${site86}" pos86)
        string(FIND "${body}" "${site86}" last86 REVERSE)
        if(start86 LESS header OR pos86 LESS start86 OR NOT last86 EQUAL pos86)
            message(FATAL_ERROR "PhotoCapture tile path changed in ${input}")
        endif()
        math(EXPR span86 "${pos86} - ${start86}")
        string(SUBSTRING "${body}" ${start86} ${span86} prefix86)
        string(FIND "${prefix86}" "\n}" end86)
        if(NOT end86 EQUAL -1 OR NOT prefix86 MATCHES "goto loc_00EC874C")
            message(FATAL_ERROR "PhotoCapture guard missing in 00EC86D8")
        endif()
        string(REPLACE "${site86}" "${site86}\n        rsx_live_draw_photo_tile230();" body "${body}")

        _gt6_photo_hook(body "00EC8DF4"
            "ctx->lr = 0x00EC8EA0; func_008E836C(ctx); DRAIN_TRAMPOLINE(ctx);\n        { int64_t a = (int32_t)ctx->gpr[3]; int64_t b = (int64_t)0; uint32_t cr_val = ((a < b) ? 8 : (a > b) ? 4 : 2) | ((ctx->xer >> 31) & 1u); ctx->cr = (ctx->cr & ~(0xFu << 0)) | (cr_val << 0); }\n        if (((ctx->cr >> 1) & 1)) goto loc_00EC93C4;"
            "        rsx_live_draw_photo_tile230();")
        _gt6_photo_hook(body "00ECC0D0"
            "vm_write8(ctx->gpr[30] + 0x194, ctx->gpr[31]);"
            "        rsx_live_draw_photo_state231(1);")
        _gt6_photo_hook(body "00EC8420"
            "vm_write8(ctx->gpr[31] + 0x194, ctx->gpr[0]);"
            "        rsx_live_draw_photo_state231(0);")
        _gt6_photo_hook(body "00EC956C"
            "void func_00EC956C(ppu_context* ctx) {\n    PPU_MM_SNAP"
            "    if (vm_read8(ctx->gpr[3] + 0x194) == 0) rsx_live_draw_photo_state231(0);")
        _gt6_photo_hook(body "00EC97C0"
            "void func_00EC97C0(ppu_context* ctx) {\n    PPU_MM_SNAP"
            "    if (vm_read8(ctx->gpr[3] + 0x194) == 0) rsx_live_draw_photo_state231(0);")

        string(SHA256 wanted "${body}")
        set(old "")
        if(EXISTS "${output}")
            file(SHA256 "${output}" old)
        endif()
        if(NOT old STREQUAL wanted)
            get_filename_component(outdir "${output}" DIRECTORY)
            file(MAKE_DIRECTORY "${outdir}")
            file(WRITE "${output}" "${body}")
        endif()
    endfunction()
    # END PHOTO_CAPTURE_0230
    if(WIN32)
        set(_photo_in "${RECOMP_DIR}/ppu_recomp_044.cpp")
        set(_photo_out "${CMAKE_CURRENT_BINARY_DIR}/generated_ppu/photo230_044.cpp")
        list(FIND RECOMP_SOURCES "${_photo_in}" _photo_idx)
        if(_photo_idx LESS 0)
            message(FATAL_ERROR "Missing PhotoCapture source ${_photo_in}")
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_photo_in}")
        gt6_stage_photo230("${_photo_in}" "${_photo_out}")
        list(REMOVE_AT RECOMP_SOURCES ${_photo_idx})
        list(INSERT RECOMP_SOURCES ${_photo_idx} "${_photo_out}")
        set_property(SOURCE "${_photo_out}" APPEND PROPERTY INCLUDE_DIRECTORIES "${RECOMP_DIR}" "${GT6_SRC_DIR}")
    endif()
    # [GT6 0238] Static PPU optimizer staging (XER.SO / CR-fold / dead-CR / dead-store / r1).
    # Runs after 0190..0230 PPU staging; never modifies tracked recompiled/*.cpp in-place.
    # GT6_PPU_FAST_0238=OFF cleanly rolls back to the untouched/pre-0238 sources.
    option(GT6_PPU_FAST_0238 "Enable 0238 static PPU optimizer staging (XER.SO / dead-CR / r1)" ON)
    set(_ppu_fast_tool "${CMAKE_CURRENT_SOURCE_DIR}/tools/gt6_ppu_opt_0238.py")
    if(GT6_PPU_FAST_0238 AND EXISTS "${_ppu_fast_tool}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_ppu_fast_tool}")
        if(NOT Python3_EXECUTABLE)
            find_package(Python3 COMPONENTS Interpreter REQUIRED)
        endif()
        set(_ppu_fast_inputs "")
        set(_ppu_fast_indices "")
        list(LENGTH RECOMP_SOURCES _recomp_len)
        math(EXPR _recomp_last "${_recomp_len} - 1")
        foreach(_ri RANGE 0 ${_recomp_last})
            list(GET RECOMP_SOURCES ${_ri} _rf)
            get_filename_component(_rf_name "${_rf}" NAME)
            if(_rf_name MATCHES "^(owner190_|producer206_|arena207_|request203_|ready204_|publish207_|head208_|driver227_|photo230_)?(ppu_recomp_)?[0-9][0-9][0-9]\\.cpp$")
                list(APPEND _ppu_fast_inputs "${_rf}")
                list(APPEND _ppu_fast_indices "${_ri}")
            endif()
        endforeach()
        if(_ppu_fast_inputs)
            set(_ppu_fast_dir "${CMAKE_CURRENT_BINARY_DIR}/ppu_fast")
            execute_process(
                COMMAND "${Python3_EXECUTABLE}" -B "${_ppu_fast_tool}"
                    --src-dir "${RECOMP_DIR}"
                    --out-dir "${_ppu_fast_dir}"
                    --files ${_ppu_fast_inputs}
                RESULT_VARIABLE _ppu_fast_rc
                OUTPUT_VARIABLE _ppu_fast_stdout
                ERROR_VARIABLE _ppu_fast_stderr
                ENCODING UTF-8)
            if(_ppu_fast_rc EQUAL 0)
                list(LENGTH _ppu_fast_inputs _pfi_len)
                math(EXPR _pfi_last "${_pfi_len} - 1")
                foreach(_pi RANGE 0 ${_pfi_last})
                    list(GET _ppu_fast_indices ${_pi} _dst_idx)
                    list(GET _ppu_fast_inputs ${_pi} _src_file)
                    get_filename_component(_src_name "${_src_file}" NAME)
                    set(_staged_file "${_ppu_fast_dir}/${_src_name}")
                    if(EXISTS "${_staged_file}")
                        list(REMOVE_AT RECOMP_SOURCES ${_dst_idx})
                        list(INSERT RECOMP_SOURCES ${_dst_idx} "${_staged_file}")
                        set_property(SOURCE "${_staged_file}" APPEND PROPERTY INCLUDE_DIRECTORIES "${RECOMP_DIR}" "${GT6_SRC_DIR}")
                    endif()
                endforeach()
                string(STRIP "${_ppu_fast_stdout}" _ppu_fast_stdout)
                message(STATUS "0238 PPU optimizer: ${_ppu_fast_stdout}")
            else()
                message(WARNING "0238 PPU optimizer failed (rc=${_ppu_fast_rc}): ${_ppu_fast_stderr}; falling back to unoptimized sources")
            endif()
        endif()
    endif()
    add_library(gt6_lifted_ppu STATIC
        ${RECOMP_SOURCES}
        ${PRX_SOURCES}
    )
    set_target_properties(gt6_lifted_ppu PROPERTIES LINKER_LANGUAGE CXX)
    list(APPEND _gt6_lifted_targets gt6_lifted_ppu)
else()
    message(STATUS "Lifted PPU core: prebuilt (${GT6_PREBUILT_PPU_LIB})")
endif()

if(SPU_LIFTED_CORE_SOURCES AND NOT _gt6_use_prebuilt_spu)
    add_library(gt6_lifted_spu STATIC
        ${SPU_LIFTED_CORE_SOURCES}
    )
    set_target_properties(gt6_lifted_spu PROPERTIES LINKER_LANGUAGE C)
    list(APPEND _gt6_lifted_targets gt6_lifted_spu)
elseif(SPU_LIFTED_CORE_SOURCES AND _gt6_use_prebuilt_spu)
    message(STATUS "Lifted SPU core: prebuilt (${GT6_PREBUILT_SPU_LIB})")
endif()

add_executable(${PROJECT_NAME}
    "${GT6_SRC_DIR}/gt6_cpu_check.c"
    "${GT6_SRC_DIR}/main.cpp"
    "${GT6_SRC_DIR}/stubs.cpp"
    "${GT6_SRC_DIR}/gt6_host.cpp"
    "${GT6_SRC_DIR}/gt6_trainer.cpp"
    "${GT6_SRC_DIR}/gt6_wall_sense.cpp"
    "${GT6_SRC_DIR}/gt6_ai_lights.cpp"
    "${GT6_SRC_DIR}/gt6_mouse.cpp"
    "${GT6_SRC_DIR}/gt6_upscale_host.cpp"
    "${GT6_SRC_DIR}/gt6_autodetail_0242.cpp"
    "${GT6_SRC_DIR}/gt6_wave2_0186.cpp"
    "${GT6_SRC_DIR}/gt6_lod_0190.cpp"
    "${GT6_SRC_DIR}/gt6_perf_0190.cpp"
    "${GT6_SRC_DIR}/gt6_owner_trace_0190.cpp"
    "${GT6_SRC_DIR}/gt6_vspu_executor.cpp"
    "${GT6_SRC_DIR}/gt6_work_scheduler.cpp"
    "${GT6_SRC_DIR}/gt6_vehicle_trace.cpp"
    "${GT6_SRC_DIR}/gt6_vehicle_hub.cpp"
    "${GT6_SRC_DIR}/gt6_shds_scanner.cpp"
    "${GT6_SRC_DIR}/gt6_patch_caves.cpp"
    "${GT6_SRC_DIR}/gt6_menu_engine.cpp"
    ${GT6_MENU_SOURCES}
    ${PS3RECOMP_SCAFFOLD}
    ${HLE_NID_TABLE}
    ${GT6_NATIVE_SPU_SOURCES}
)


# The lifted SPU sources use bare #include "spu_context.h". Scope that include
# directory (and their flags) to those TUs alone: adding it to the whole target
# changes the compile command of every lifted PPU TU, and those are large enough
# that the needless rebuild is measured in tens of minutes.
#   SPU_USE_DISPATCH_MT -- route SPU_IB_DISPATCH through the musttail path.
#   -O2                 -- the target-wide -O1 exists for the huge PPU TUs; the
#                          SPU sources are small and decode-hot, so they get
#                          full optimization. The last -O on the line wins.
if(SPU_SOURCES)
    # GT6_SPU_CG_HELPERS ([GT6 0193], 2026-11-27): SSE4.1 forms of the SPU integer helpers spu_helpers.h still does
    # with scalar code (nand nor andc orc, cbd chd cdd cbx chx cdx, shli shlhi rotmi rotmhi, rotqmbii), from Project
    # Tourline 5 (MIT; runtime/spu/spu_codegen_helpers.h). Bit-identical (ps3recomp tests/test_spu_cg_helpers.c). A
    # compile-time choice: an A/B is two builds, each with a PGO profile of its own (a changed helper changes the
    # lifted functions, and a profile taken without it no longer fits them).
    option(GT6_SPU_CG_HELPERS "SSE4.1 forms of the scalar SPU integer helpers (Project Tourline 5)" OFF)
    # GT6_SPU_LS_VEC ([GT6 0161], upstream ps3recomp 69310015): an SPU local-store quadword as one 16-byte access and
    # one pshufb instead of four 32-bit bswapped ones (a store-forwarding stall on every lqd / stqd); the lifted SPU
    # sources and the runtime (its interpreter) both. Compile-time, as GT6_SPU_CG_HELPERS.
    option(GT6_SPU_LS_VEC "SPU local-store quadword access as one load / store + pshufb (upstream SPU_LS_VEC)" OFF)
    # Either option may also be AB ([GT6 0165]): both forms compiled, picked at run time (SPU_CG_ON=1 / SPU_LS_VEC_ON=1,
    # or the in-run A/B GT6_AB=cg,lsvec) - a measuring build; a release takes the winner as ON or OFF.
    # GT6_SPU_WRCH_INLINE ([GT6 0173]): the lifted code stores the DMA argument channels (MFC_LSA .. MFC_TagID) and
    # MFC_WrTagMask into the context inline instead of calling spu_wrch (runtime/spu/spu_helpers.h). ON = always,
    # AB = a measuring build (the in-run A/B "wrch", GT6_SPU_WRCH_INLINE=0 off), OFF = every write calls spu_wrch.
    # Default ON since 2026-11-28 (two in-run A/B: -0.83 +- 1.08 and -1.11 +- 0.61 ms a frame, NOTES [GT6 0173]).
    set(GT6_SPU_WRCH_INLINE "ON" CACHE STRING "Inline stores of the lifted SPU code's DMA argument channels: ON, AB or OFF")
    # [GT6 0272, Phase 6B-1] four compile-time levers that shrink the machine code of the lifted SPU sources. Each is
    # opt-in per translation unit (a file built without the macro is the program of before) and each turns OFF alone.
    #   GT6_SPU_ASSUME_RZ    SPU_ASSUME_RZ=1 on the lifted sources: spu__x8_rz() / spu__xv_rz() are the constant 1 (no
    #                        fnstcw + branch per float op). Needs every SPU thread to be in the SPU float mode inside
    #                        spu_run_with_halt, so the runtime is built with SPU_FLOAT_RZ_LOCKED=1 (the mode is
    #                        unconditional: SPU_FLOAT_RZ=0 and the A/B "rz" can no longer turn it off) and main.cpp,
    #                        ALONE, with GT6_SPU_ASSUME_RZ=1 (it prints a warning for SPU_FLOAT_RZ=0 / ignores "rz").
    #   GT6_SPU_NO_GS        /GS- on the lifted SPU sources (no stack cookie in their frames); clang-cl only.
    #   GT6_SPU_CTX_TRAMPOLINE  SPU_CTX_TRAMPOLINE=1: the pending-transfer pointer is spu_context::trampoline_fn instead
    #                        of a thread-local. Lifted sources AND runtime together or neither (with the macro the
    #                        thread-local no longer exists, so a mixed build does not link).
    #   GT6_SPU_NO_LS_DIAG   SPU_NO_LS_DIAG=1: no diagnostic branch per local-store quadword load / store (SPU_LS_WATCH,
    #                        SPU_LS_LOWREAD, SPU_SMC_WATCH, SPU_WWS_PROBE no longer see the lifted code's accesses).
    option(GT6_SPU_ASSUME_RZ "Lifted SPU code assumes the SPU float mode (MXCSR round toward zero): no mode test per float op" ON)
    option(GT6_SPU_NO_GS "Disable stack cookies on lifted SPU TUs" ON)
    option(GT6_SPU_CTX_TRAMPOLINE "SPU pending-transfer pointer in the context instead of a thread-local" ON)
    option(GT6_SPU_NO_LS_DIAG "Compile out LS read/write diagnostic branches on lifted SPU TUs" ON)
    message(STATUS "Lifted SPU 6B-1 levers: ASSUME_RZ=${GT6_SPU_ASSUME_RZ} NO_GS=${GT6_SPU_NO_GS} CTX_TRAMPOLINE=${GT6_SPU_CTX_TRAMPOLINE} NO_LS_DIAG=${GT6_SPU_NO_LS_DIAG}")
    set(_gt6_spu_defs "SPU_USE_DISPATCH_MT;SPU_CALL_FAST_PATH")
    if(GT6_SPU_ASSUME_RZ)
        list(APPEND _gt6_spu_defs SPU_ASSUME_RZ=1)
        target_compile_definitions(ps3recomp_runtime PRIVATE SPU_FLOAT_RZ_LOCKED=1)
        # main.cpp alone (APPEND: keep whatever the file already has); never target-wide on the exe, which holds the huge PPU sources.
        set_property(SOURCE "${GT6_SRC_DIR}/main.cpp" APPEND PROPERTY COMPILE_DEFINITIONS GT6_SPU_ASSUME_RZ=1)
    endif()
    if(GT6_SPU_CTX_TRAMPOLINE)
        list(APPEND _gt6_spu_defs SPU_CTX_TRAMPOLINE=1)
        target_compile_definitions(ps3recomp_runtime PRIVATE SPU_CTX_TRAMPOLINE=1)
    endif()
    if(GT6_SPU_NO_LS_DIAG)
        list(APPEND _gt6_spu_defs SPU_NO_LS_DIAG=1)
    endif()
    if(GT6_SPU_WRCH_INLINE STREQUAL "AB")
        list(APPEND _gt6_spu_defs SPU_WRCH_INLINE=2)
    elseif(GT6_SPU_WRCH_INLINE)
        list(APPEND _gt6_spu_defs SPU_WRCH_INLINE=1)
    endif()
    if(GT6_SPU_CG_HELPERS STREQUAL "AB")
        list(APPEND _gt6_spu_defs SPU_CODEGEN_HELPERS=2)
    elseif(GT6_SPU_CG_HELPERS)
        list(APPEND _gt6_spu_defs SPU_CODEGEN_HELPERS)
    endif()
    if(GT6_SPU_LS_VEC STREQUAL "AB")
        list(APPEND _gt6_spu_defs SPU_LS_VEC=2)
        target_compile_definitions(ps3recomp_runtime PRIVATE SPU_LS_VEC=2)
    elseif(GT6_SPU_LS_VEC)
        list(APPEND _gt6_spu_defs SPU_LS_VEC=1)
        target_compile_definitions(ps3recomp_runtime PRIVATE SPU_LS_VEC=1)
    endif()
    set_source_files_properties(${SPU_SOURCES} PROPERTIES
        INCLUDE_DIRECTORIES "${PS3RECOMP_DIR}/runtime/spu"
        # SPU_CALL_FAST_PATH (2026-11-18): the call bracket's ordinary outcome inline (spu_context.h, [GT6 0053]).
        COMPILE_DEFINITIONS "${_gt6_spu_defs}")
    # GT6_SPU_SIMD (AVX2 | SSE41 | OFF): the instruction set the lifted SPU code is compiled for.
    # runtime/spu/spu_helpers.h has SSE4.1 forms of the hot SPU ops (shufb, rotqby, selb, ...) and AVX2 forms of
    # the per-lane variable shifts, each chosen by __SSE4_1__ / __AVX2__ at compile time and bit-identical to the
    # scalar reference (the kit's tests/test_spu_int_x86.c). The kit gives -msse4.1 to its runtime library only, so
    # until 2026-11-16 every lifted GT6 job module was compiled for baseline x86-64 and ran the scalar byte loops:
    # sampling a drive found 30% of the five PDI SPU threads' time in one pixel loop of the post-process job
    # (module 93bac52467cc, LS 0x6F20). OFF = that old build. AVX2 needs a CPU from 2013 (Intel) / 2015 (AMD) on.
    set(GT6_SPU_SIMD "AVX2" CACHE STRING "Instruction set for the lifted SPU code: AVX2, SSE41 or OFF")
    set(_gt6_spu_opts "-O2" "-Wno-unsafe-buffer-usage")
    # -mfma since 2026-11-16: the SPU_FLOAT_RZ forms of fa/fs/fm/fma in spu_helpers.h use one native op a vector
    # and need FMA3 for the fused multiply-add (every AVX2 CPU of Intel and AMD has it). -ffp-contract=off stays,
    # so the compiler itself never fuses anything.
    if(GT6_SPU_SIMD STREQUAL "AVX2")
        list(APPEND _gt6_spu_opts -msse4.1 -mavx2 -mfma)
    elseif(GT6_SPU_SIMD STREQUAL "SSE41")
        list(APPEND _gt6_spu_opts -msse4.1)
    endif()
    if(GT6_SPU_NO_GS AND MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        list(APPEND _gt6_spu_opts /GS-)   # [GT6 0272, Phase 6B-1] the lifted SPU sources only (SPU_SOURCES below)
    endif()
    if(NOT MSVC OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        set_source_files_properties(${SPU_SOURCES} PROPERTIES COMPILE_OPTIONS "${_gt6_spu_opts}")
    endif()
    message(STATUS "Lifted SPU SIMD: ${GT6_SPU_SIMD}")
endif()

# app.rc carries the icon, the version block and the manifest, and needs a
# resource compiler. Listing it as a source on a host that has none is not a
# link error, it is a "no rule to make" for a file nothing can consume.
# Only the host uses the bridge. Standalone engine and kernel tests have no host dependency.
set_property(SOURCE "${GT6_SRC_DIR}/gt6_native_smoothmesh.c" APPEND PROPERTY COMPILE_DEFINITIONS GT6_WAVE2_LINK=1 GT6_BATCH187_LINK=1)
if(_upper_ready)
    set_property(SOURCE "${_upper_out}" APPEND PROPERTY INCLUDE_DIRECTORIES "${_upper_dir}" "${GT6_SRC_DIR}")
    set_property(SOURCE "${GT6_SRC_DIR}/gt6_native_smoothmesh.c" APPEND PROPERTY COMPILE_DEFINITIONS GT6_UPPER188_LINK=1)
    if(_job189_ready)
        if(_prefix200_ready)
            set_property(SOURCE "${GT6_SRC_DIR}/gt6_native_smoothmesh.c" "${GT6_SRC_DIR}/gt6_wave2_0186.cpp"
                APPEND PROPERTY COMPILE_DEFINITIONS GT6_PREFIX_0200_STAGED=1)
            if(_lead201_ready)
                if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/prepare_pipeline_0204.py")
                    set_property(SOURCE "${_upper_out}" APPEND PROPERTY COMPILE_DEFINITIONS GT6_PIPE_0204_STAGED=1)
                endif()
                set_property(SOURCE "${GT6_SRC_DIR}/gt6_native_smoothmesh.c" "${GT6_SRC_DIR}/gt6_wave2_0186.cpp"
                    APPEND PROPERTY COMPILE_DEFINITIONS GT6_LEAD_0201_STAGED=1 GT6_FUSE_0202_STAGED=1 GT6_BATCH_0204_STAGED=1)
            endif()
        endif()
        set_property(SOURCE "${GT6_SRC_DIR}/gt6_native_smoothmesh.c" APPEND PROPERTY COMPILE_DEFINITIONS GT6_JOB189_LINK=1)
    else()
        set_property(SOURCE "${GT6_SRC_DIR}/gt6_wave2_0186.cpp" APPEND PROPERTY COMPILE_DEFINITIONS GT6_NO_JOB189=1)
    endif()
else()
    set_property(SOURCE "${GT6_SRC_DIR}/gt6_wave2_0186.cpp" APPEND PROPERTY COMPILE_DEFINITIONS GT6_NO_UPPER188=1)
endif()
if(_copy_ready)
    set_property(SOURCE "${_copy_out}" APPEND PROPERTY INCLUDE_DIRECTORIES "${_copy_dir}" "${GT6_SRC_DIR}")
endif()
if(_args_ready)
    set_property(SOURCE "${_args_out}" APPEND PROPERTY INCLUDE_DIRECTORIES "${_args_dir}" "${GT6_SRC_DIR}")
endif()
foreach(_p234_pair IN LISTS _p234_inc_pairs)
    string(REPLACE "|" ";" _p234_parts "${_p234_pair}")
    list(GET _p234_parts 0 _p234_src_file)
    list(GET _p234_parts 1 _p234_mod_dir)
    set_property(SOURCE "${_p234_src_file}" APPEND PROPERTY INCLUDE_DIRECTORIES "${_p234_mod_dir}" "${GT6_SRC_DIR}")
endforeach()

if(WIN32 AND EXISTS "${GT6_SRC_DIR}/app.rc")
    target_sources(${PROJECT_NAME} PRIVATE "${GT6_SRC_DIR}/app.rc")
endif()
if(WIN32 AND EXISTS "${GT6_SRC_DIR}/app.manifest")
    target_sources(${PROJECT_NAME} PRIVATE "${GT6_SRC_DIR}/app.manifest")
endif()

foreach(_gt6_inc_t ${PROJECT_NAME} ${_gt6_lifted_targets})
    target_include_directories(${_gt6_inc_t} PRIVATE
        "${RECOMP_DIR}"                            # the generated ppu_recomp.h
        "${PS3RECOMP_DIR}/include"
        "${PS3RECOMP_DIR}/runtime/ppu"
        "${PS3RECOMP_DIR}/runtime/spu"
        "${PS3RECOMP_DIR}/runtime/memory"
        "${PS3RECOMP_DIR}/runtime/syscalls"
        "${PS3RECOMP_DIR}/runtime/platform"        # win32_compat.h and friends
        "${PS3RECOMP_DIR}/libs/video"
        "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    if(NOT GT6_SRC_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        target_include_directories(${_gt6_inc_t} PRIVATE "${GT6_SRC_DIR}")
    endif()
endforeach()

if(_gt6_use_prebuilt_ppu)
    target_link_libraries(${PROJECT_NAME} PRIVATE "${GT6_PREBUILT_PPU_LIB}")
    if(MSVC)
        target_link_options(${PROJECT_NAME} PRIVATE "/WHOLEARCHIVE:${GT6_PREBUILT_PPU_LIB}")
    elseif(APPLE)
        target_link_options(${PROJECT_NAME} PRIVATE "-Wl,-force_load,${GT6_PREBUILT_PPU_LIB}")
    else()
        target_link_options(${PROJECT_NAME} PRIVATE "-Wl,--whole-archive" "${GT6_PREBUILT_PPU_LIB}" "-Wl,--no-whole-archive")
    endif()
else()
    target_link_libraries(${PROJECT_NAME} PRIVATE gt6_lifted_ppu)
    if(MSVC)
        target_link_options(${PROJECT_NAME} PRIVATE "/WHOLEARCHIVE:$<TARGET_FILE:gt6_lifted_ppu>")
    elseif(APPLE)
        target_link_options(${PROJECT_NAME} PRIVATE "-Wl,-force_load,$<TARGET_FILE:gt6_lifted_ppu>")
    else()
        target_link_options(${PROJECT_NAME} PRIVATE "-Wl,--whole-archive" "$<TARGET_FILE:gt6_lifted_ppu>" "-Wl,--no-whole-archive")
    endif()
endif()

if(SPU_LIFTED_CORE_SOURCES)
    if(_gt6_use_prebuilt_spu)
        target_link_libraries(${PROJECT_NAME} PRIVATE "${GT6_PREBUILT_SPU_LIB}")
        if(MSVC)
            target_link_options(${PROJECT_NAME} PRIVATE "/WHOLEARCHIVE:${GT6_PREBUILT_SPU_LIB}")
        elseif(APPLE)
            target_link_options(${PROJECT_NAME} PRIVATE "-Wl,-force_load,${GT6_PREBUILT_SPU_LIB}")
        else()
            target_link_options(${PROJECT_NAME} PRIVATE "-Wl,--whole-archive" "${GT6_PREBUILT_SPU_LIB}" "-Wl,--no-whole-archive")
        endif()
    else()
        target_link_libraries(${PROJECT_NAME} PRIVATE gt6_lifted_spu)
        if(MSVC)
            target_link_options(${PROJECT_NAME} PRIVATE "/WHOLEARCHIVE:$<TARGET_FILE:gt6_lifted_spu>")
        elseif(APPLE)
            target_link_options(${PROJECT_NAME} PRIVATE "-Wl,-force_load,$<TARGET_FILE:gt6_lifted_spu>")
        else()
            target_link_options(${PROJECT_NAME} PRIVATE "-Wl,--whole-archive" "$<TARGET_FILE:gt6_lifted_spu>" "-Wl,--no-whole-archive")
        endif()
    endif()
endif()

target_link_libraries(${PROJECT_NAME} PRIVATE
    ps3recomp_runtime
)

if(MSVC AND GT6_LINK_THREADS GREATER 0)
    target_link_options(${PROJECT_NAME} PRIVATE "/threads:${GT6_LINK_THREADS}")
endif()

# Sakatsuku: GT6_NOICF=ON keeps every lifted function a separate host body.
# lld-link folds identical functions by default in Release (/OPT:ICF), so all
# the guest functions with the same body (e.g. every "li r3,0; blr") share one
# host function and PS3_SAMPLE attributes their samples to one of their names.
option(GT6_NOICF "Disable identical-code folding (accurate PS3_SAMPLE names)" OFF)
if(GT6_NOICF AND MSVC)
    target_link_options(${PROJECT_NAME} PRIVATE /OPT:NOICF)
endif()
# A linker map beside the exe: SAKA_HOST_SAMPLE's addresses resolve against it
# (tools/host_sample_report.py). No effect on the program.
if(MSVC)
    target_link_options(${PROJECT_NAME} PRIVATE "/MAP:${CMAKE_CURRENT_BINARY_DIR}/GT6Recomp.map")
endif()

# ---------------------------------------------------------------------------
# DualSense (and any other SDL2 game controller) on Windows.
# ps3recomp builds its SDL2 cellPad backend only off Windows; with the official
# SDL2 VC package in third_party/SDL2 we turn it on here. The keyboard fallback
# keeps working (patches/0001-cellpad-keyboard-fallback-for-any-windows-backend.patch).
# Without the package the build stays on XInput + keyboard, as before.
# ---------------------------------------------------------------------------
set(GT6_SDL2_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL2" CACHE PATH
    "Root of the SDL2 VC development package (include/, lib/x64/)")
if(WIN32 AND EXISTS "${GT6_SDL2_DIR}/lib/x64/SDL2.lib")
    # cellPad.c includes <SDL2/SDL.h>; the VC package ships its headers flat in
    # include/, so a generated include/SDL2 folder provides that layout.
    set(GT6_SDL2_INC "${CMAKE_BINARY_DIR}/sdl2_include")
    file(MAKE_DIRECTORY "${GT6_SDL2_INC}/SDL2")
    file(GLOB _gt6_sdl2_headers "${GT6_SDL2_DIR}/include/*.h")
    file(COPY ${_gt6_sdl2_headers} DESTINATION "${GT6_SDL2_INC}/SDL2")
    target_compile_definitions(ps3recomp_runtime PRIVATE PS3RECOMP_PAD_USE_SDL2 SDL_MAIN_HANDLED)
    target_include_directories(ps3recomp_runtime PRIVATE "${GT6_SDL2_INC}")
    target_link_libraries(ps3recomp_runtime PRIVATE "${GT6_SDL2_DIR}/lib/x64/SDL2.lib")
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${GT6_SDL2_DIR}/lib/x64/SDL2.dll" "$<TARGET_FILE_DIR:${PROJECT_NAME}>")
    # sdl2-compat (the SDL2 API on top of SDL3) as SDL2.dll needs SDL3.dll beside
    # it; SDL3's drivers are what read the 2026 Steam Controller. Put SDL3.dll
    # into lib/x64 next to SDL2.dll and it is copied as well.
    if(EXISTS "${GT6_SDL2_DIR}/lib/x64/SDL3.dll")
        add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${GT6_SDL2_DIR}/lib/x64/SDL3.dll" "$<TARGET_FILE_DIR:${PROJECT_NAME}>")
        message(STATUS "Pad backend:     SDL2 API on SDL3 (sdl2-compat, ${GT6_SDL2_DIR}) + keyboard fallback")
    else()
        message(STATUS "Pad backend:     SDL2 (${GT6_SDL2_DIR}) + keyboard fallback (no SDL3.dll: no 2026 Steam Controller)")
    endif()
else()
    message(STATUS "Pad backend:     XInput + keyboard (no third_party/SDL2)")
endif()

# ---------------------------------------------------------------------------
# Opt-in native Logitech G29/G27/G923 USB & FFB bridge (MIT).
# Default ON on Windows when SDL2 + gt6-native-g27 are present; stays inert at
# runtime unless GT6_NATIVE_G27=1 is set (motor OFF unless
# GT6_NATIVE_G27_TORQUE=EXPERIMENTAL).
# ---------------------------------------------------------------------------
set(_GT6_NATIVE_G27_DEFAULT OFF)
if(WIN32 AND EXISTS "${GT6_SDL2_DIR}/lib/x64/SDL2.lib"
         AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/gt6-native-g27/integration/gt6_native_runtime.c")
    set(_GT6_NATIVE_G27_DEFAULT ON)
endif()
option(GT6_NATIVE_G27_COMPLETE_HLE "Integrated GT6 cellUsbd HLE for native Logitech G29/G27/G923 wheel/FFB" ${_GT6_NATIVE_G27_DEFAULT})
if(GT6_NATIVE_G27_COMPLETE_HLE)
    set(GT6_NATIVE_G27_DIR "${CMAKE_CURRENT_SOURCE_DIR}/gt6-native-g27" CACHE PATH
        "Source directory of the opt-in native GT6 G27 USB integration")
    if(NOT (WIN32 AND EXISTS "${GT6_SDL2_DIR}/lib/x64/SDL2.lib"))
        message(FATAL_ERROR "GT6 native G27 HLE requested, but SDL2 Windows development package is missing: ${GT6_SDL2_DIR}")
    endif()
    if(NOT EXISTS "${GT6_NATIVE_G27_DIR}/integration/gt6_native_runtime.c")
        message(FATAL_ERROR "GT6 native G27 HLE requested, but gt6-native-g27 sources are missing: ${GT6_NATIVE_G27_DIR}")
    endif()
    target_sources(ps3recomp_runtime PRIVATE
        "${GT6_NATIVE_G27_DIR}/ffb_core.c"
        "${GT6_NATIVE_G27_DIR}/vusb_g27.c"
        "${GT6_NATIVE_G27_DIR}/wheel_bus.c"
        "${GT6_NATIVE_G27_DIR}/lv2_usb_bridge.c"
        "${GT6_NATIVE_G27_DIR}/lv2_usb_abi.c"
        "${GT6_NATIVE_G27_DIR}/hle_usb_bridge.c"
        "${GT6_NATIVE_G27_DIR}/lv2_usb_sync.c"
        "${GT6_NATIVE_G27_DIR}/perf_metrics.c"
        "${GT6_NATIVE_G27_DIR}/ffb_pump.c"
        "${GT6_NATIVE_G27_DIR}/g29_input.c"
        "${GT6_NATIVE_G27_DIR}/sdl_ffb_backend.c"
        "${GT6_NATIVE_G27_DIR}/integration/gt6_hle_registration.c"
        "${GT6_NATIVE_G27_DIR}/integration/gt6_native_runtime.c")
    target_include_directories(ps3recomp_runtime PRIVATE
        "${GT6_NATIVE_G27_DIR}"
        "${GT6_NATIVE_G27_DIR}/integration"
        "${PS3RECOMP_DIR}/runtime/syscalls"
        "${PS3RECOMP_DIR}/runtime/ppu")
    target_compile_definitions(ps3recomp_runtime PRIVATE
        GT6_NATIVE_G27_INTEGRATION=1
        GT6_NATIVE_G27_HLE_ABI_COMPLETE=1
        GT6_USB_QPC_CLOCK=1
        GT6_USB_COALESCE=1)
    option(GT6_NATIVE_G27_DIAGNOSTICS "Collect QPC native G29/USB/SDL timing histograms" OFF)
    if(GT6_NATIVE_G27_DIAGNOSTICS)
        target_compile_definitions(ps3recomp_runtime PRIVATE GT6_PERF=1)
    endif()
    # ppu_hle.cpp and ppu_loader.cpp are built by GT6Recomp, not ps3recomp_runtime.
    # Scope the native G27 integration define to those two files so generated PPU
    # translation units do not rebuild.
    set_source_files_properties(
        "${PS3RECOMP_DIR}/runtime/ppu/ppu_hle.cpp"
        "${PS3RECOMP_DIR}/runtime/ppu/ppu_loader.cpp" PROPERTIES
        COMPILE_DEFINITIONS GT6_NATIVE_G27_INTEGRATION=1
        INCLUDE_DIRECTORIES "${GT6_NATIVE_G27_DIR}/integration")
    message(STATUS "GT6 native G27:  HLE=ON (runtime opt-in GT6_NATIVE_G27=1; motor OFF by default)")
endif()

# The runtime is C++, and on Apple also Objective-C. Letting CMake infer the
# link language from the generated C would leave the C++ standard library out.
set_target_properties(${PROJECT_NAME} PROPERTIES LINKER_LANGUAGE CXX)

# Windows system import libraries. dbghelp symbolizes crash-handler addresses
# against the PDB, user32 and gdi32 are what the backend's window and its GDI
# present are made of, and winmm is timeBeginPeriod. None of the four names
# anything a POSIX linker can find; the D3D12 backend's own imports come in
# through the #pragma comment(lib) in libs/video/rsx_d3d12_backend.c.
if(WIN32)
    # Decode the game's H.264 access units with the Windows hardware video
    # decoder. Guest APIs retain their PS3 memory/PTS contracts.
    target_sources(ps3recomp_runtime PRIVATE "${PS3RECOMP_DIR}/libs/codec/vdec_mf.cpp")
    target_compile_definitions(ps3recomp_runtime PRIVATE PS3RECOMP_MF_RUNTIME)
    target_link_libraries(ps3recomp_runtime PUBLIC mfplat mfuuid wmcodecdspuuid d3d11 ole32)
    target_link_libraries(${PROJECT_NAME} PRIVATE
        dbghelp
        user32
        gdi32
        winmm
    )
endif()

# ---------------------------------------------------------------------------
# Compiler-specific flags
# ---------------------------------------------------------------------------
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    foreach(_gt6_cf_t ${PROJECT_NAME} ${_gt6_lifted_targets})
        target_compile_options(${_gt6_cf_t} PRIVATE
            -Wall -Wextra -Wno-unused-parameter
            -fno-strict-aliasing
            # The lift spells PPC arithmetic as signed C arithmetic, which must wrap;
            # without this, clang exploits overflow UB (e.g. folds "x*x < 0" to false).
            -fwrapv
            # The target-wide -O1 the SPU note above relies on, for a build whose
            # configuration sets no optimisation level (no CMAKE_BUILD_TYPE, or one
            # CMake has no defaults for). Without it every lifted PPU TU compiled at
            # -O0: each static inline helper (ppc_rlw64, vmx_w, vm_read32_inl) is a
            # real call that spills to the stack, and those calls were most of the
            # PPU thread's profile. -O1 keeps the huge TUs' build time sane. Debug
            # and the optimised configurations keep their own levels.
            $<$<NOT:$<CONFIG:Debug,Release,RelWithDebInfo,MinSizeRel>>:-O1>
        )
    endforeach()
elseif(MSVC)
    foreach(_gt6_cf_t ${PROJECT_NAME} ${_gt6_lifted_targets})
        target_compile_options(${_gt6_cf_t} PRIVATE
            /W3 /wd4100 /wd4244 /wd4267
            /Zc:__cplusplus         # report correct __cplusplus value
            # ppu_recomp.h defines PPU_FENCE, the lowering of the guest's
            # sync/lwsync/eieio/isync, and in C that is <stdatomic.h>. The lifter
            # writes C++ by default, but --single-file writes ppu_recomp.c, and a
            # port that took it would not compile without this. The runtime's own
            # build already carries the same flag for the same reason.
            /experimental:c11atomics
        )
        target_compile_definitions(${_gt6_cf_t} PRIVATE
            _CRT_SECURE_NO_WARNINGS
        )
    endforeach()
endif()

# ---------------------------------------------------------------------------
# [GT6 0132] The instruction set and the profile of everything in this target
# ---------------------------------------------------------------------------
# GT6_PPU_ARCH (OFF | V3): the lifted PPU code and the port's own sources were compiled for baseline x86-64 - every
# big-endian load and store of the guest a mov + bswap, cntlzw a bsr with a branch, fmadd a call into the C library -
# while the lifted SPU code already needs AVX2 + FMA (GT6_SPU_SIMD), so the port runs on no CPU without them anyway.
# V3 = AVX2, FMA, BMI1/2, LZCNT, MOVBE, POPCNT, F16C (x86-64-v3: every CPU that has AVX2). -ffp-contract=off keeps the
# compiler from fusing a multiply and an add by itself: the guest's fmul + fadd stay two roundings, its fmadd one.
set(GT6_PPU_ARCH "OFF" CACHE STRING "Instruction set of the lifted PPU code and the port's sources: OFF (baseline x86-64) or V3")
# (both options go to the engine's runtime library as well - the renderer, the FIFO walker, the SPU channels and
# interpreter, the system calls: the draw thread and a tenth of the SPU threads' time are in there)
set(_gt6_tuned_targets ${PROJECT_NAME} ps3recomp_runtime ${_gt6_lifted_targets})
if(GT6_PPU_ARCH STREQUAL "V3" AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    foreach(_t ${_gt6_tuned_targets})
        target_compile_options(${_t} PRIVATE -mavx2 -mfma -mbmi -mbmi2 -mlzcnt -mmovbe -mpopcnt -mf16c /clang:-ffp-contract=off)
    endforeach()
endif()
# [GT6 0232] gt6_cpu_check.c is the exe's real entry point (/ENTRY) and checks CPUID / XGETBV before any code that was
# compiled for V3 runs: compiled WITHOUT those instruction sets (the later -mno-* wins over the target's -m* above), no
# stack protector, no profile counters, no C library. It then calls the CRT's mainCRTStartup. Public issue #26.
if(MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    set_source_files_properties("${GT6_SRC_DIR}/gt6_cpu_check.c" PROPERTIES COMPILE_OPTIONS
        "-mno-avx512f;-mno-avx2;-mno-avx;-mno-fma;-mno-bmi2;-mno-bmi;-mno-lzcnt;-mno-movbe;-mno-popcnt;-mno-f16c;/GS-;/clang:-fno-profile-instr-generate;/clang:-fno-builtin")
    target_link_options(${PROJECT_NAME} PRIVATE /ENTRY:gt6_cpu_entry)
    target_link_libraries(${PROJECT_NAME} PRIVATE user32)
endif()
message(STATUS "PPU / port instruction set: ${GT6_PPU_ARCH}")
# AUTO uses the measured 0219 shader preparation and 16-car race profile for Clang releases.
# Profiles stay local. A source checkout without one still builds normally.
# GEN writes default_*.profraw every 20 s. Merge with llvm-profdata and select
# a custom profile with -DGT6_PGO=USE -DGT6_PGO_DATA=<file.profdata>.
set(GT6_PGO "AUTO" CACHE STRING "Profile-guided optimisation: AUTO, OFF, GEN or USE")
set(GT6_PGO_DATA "" CACHE FILEPATH "Override the default release profile (.profdata)")
set(_gt6_release_profile "${CMAKE_CURRENT_SOURCE_DIR}/pgo/gt6_0240_20261230_132626.profdata")
if(GT6_PGO STREQUAL "AUTO")
    set(GT6_PGO "OFF")
    if(CMAKE_BUILD_TYPE STREQUAL "Release" AND CMAKE_CXX_COMPILER_ID MATCHES "Clang"
       AND (GT6_PGO_DATA OR EXISTS "${_gt6_release_profile}"))
        set(GT6_PGO "USE")
    endif()
endif()
if(GT6_PGO STREQUAL "GEN" AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    foreach(_t ${_gt6_tuned_targets})
        target_compile_options(${_t} PRIVATE /clang:-fprofile-generate)
    endforeach()
    target_compile_definitions(${PROJECT_NAME} PRIVATE GT6_PGO_GEN)
    target_sources(${PROJECT_NAME} PRIVATE "${GT6_SRC_DIR}/gt6_pgo.cpp")
    # (CMake drives the linker itself, so the compiler's driver does not add the profile runtime)
    get_filename_component(_gt6_cl_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    file(GLOB _gt6_prof_lib "${_gt6_cl_dir}/../lib/clang/*/lib/windows/clang_rt.profile-x86_64.lib")
    target_link_libraries(${PROJECT_NAME} PRIVATE ${_gt6_prof_lib})
elseif(GT6_PGO STREQUAL "USE" AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    if(NOT GT6_PGO_DATA AND EXISTS "${_gt6_release_profile}")
        file(SHA256 "${_gt6_release_profile}" _gt6_profile_sha256)
        if(NOT _gt6_profile_sha256 STREQUAL "2fef28b1d20312b9c3fe80d29f236c0b572eaa9a2e431a912239ac1c551780f3")
            message(FATAL_ERROR "Unexpected 0240 release profile. Restore the measured file or set GT6_PGO_DATA explicitly.")
        endif()
        get_filename_component(GT6_PGO_DATA "${_gt6_release_profile}" REALPATH)
    endif()
    if(NOT EXISTS "${GT6_PGO_DATA}")
        message(FATAL_ERROR "GT6_PGO=USE needs GT6_PGO_DATA=<file.profdata>")
    endif()
    message(STATUS "PGO profile: ${GT6_PGO_DATA}")
    set(_gt6_pgo_use_targets ${PROJECT_NAME} ps3recomp_runtime)
    if(EXISTS "${PS3RECOMP_DIR}/libs/video/rsx_live_draw.c" AND "${PS3RECOMP_DIR}/libs/video/rsx_live_draw.c" IS_NEWER_THAN "${GT6_PGO_DATA}")
        message(STATUS "PGO: ${GT6_PGO_DATA} is older than rsx_live_draw.c; skipping stale IR-PGO on ps3recomp_runtime (re-run GT6_PGO=GEN to refresh)")
        set(_gt6_pgo_use_targets ${PROJECT_NAME})
    endif()
    foreach(_t ${_gt6_pgo_use_targets})
        target_compile_options(${_t} PRIVATE "/clang:-fprofile-use=${GT6_PGO_DATA}" -Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date -Wno-backend-plugin)
    endforeach()
    if(_gt6_lifted_targets)
        set(_gt6_lifted_pgo_data "${GT6_PGO_DATA}")
        if(GT6_PGO_LIFTED_DATA AND EXISTS "${GT6_PGO_LIFTED_DATA}")
            get_filename_component(_gt6_lifted_pgo_data "${GT6_PGO_LIFTED_DATA}" REALPATH)
            message(STATUS "PGO lifted core: ${_gt6_lifted_pgo_data}")
        endif()
        foreach(_t ${_gt6_lifted_targets})
            target_compile_options(${_t} PRIVATE "/clang:-fprofile-use=${_gt6_lifted_pgo_data}" -Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date -Wno-backend-plugin)
        endforeach()
    endif()
endif()
message(STATUS "Profile-guided optimisation: ${GT6_PGO}")

# The lifted translation units are machine-generated and can run to hundreds of
# thousands of lines each, so they get their own flags:
#
#   - warnings off. They are about generated code and nobody will act on them,
#     and at this volume they bury the diagnostics that matter.
#   - no floating-point contraction. arm64 fuses a multiply and an add by
#     default; a PPC fmadd is spelt as one where the lifter means one.
#   - /bigobj on MSVC. A single lifted file routinely passes the 65,536-section
#     limit of the default object format.
if(MSVC)
    set_source_files_properties(${RECOMP_SOURCES} ${PRX_LIFTED_SOURCES} PROPERTIES
        COMPILE_OPTIONS "/w;/bigobj")
else()
    set_source_files_properties(${RECOMP_SOURCES} ${PRX_LIFTED_SOURCES} PROPERTIES
        COMPILE_OPTIONS "-w;-ffp-contract=off")
endif()

# ---------------------------------------------------------------------------
# Install
# ---------------------------------------------------------------------------
install(TARGETS ${PROJECT_NAME} RUNTIME DESTINATION bin)

# ---------------------------------------------------------------------------
# The window launcher (macOS)
# ---------------------------------------------------------------------------
# A title that replaces its executable (sys_game_process_exitspawn, done by a
# port as an exec) loses its window with the old process image. The launcher
# holds the window for the whole session instead: it runs the port with
# PS3RECOMP_HOST_SURFACES set, the Metal backend renders into IOSurfaces it
# shares (libs/video/rsx_host_surface.h), and the image an exec brings up
# attaches to the same window again. One Objective-C file and no runtime
# library, so it builds in seconds:
#
#   ./MyGameRecomp_window [--title T] [--size WxH] -- ./MyGameRecomp <args>
if(APPLE)
    enable_language(OBJC)
    add_executable(${PROJECT_NAME}_window "${PS3RECOMP_DIR}/tools/host_window/host_window.m")
    target_include_directories(${PROJECT_NAME}_window PRIVATE "${PS3RECOMP_DIR}/libs/video")
    target_compile_definitions(${PROJECT_NAME}_window PRIVATE HOST_WINDOW_TITLE="${PROJECT_NAME}")
    target_compile_options(${PROJECT_NAME}_window PRIVATE -fobjc-arc -Wall -Wextra -Wno-unused-parameter)
    target_link_libraries(${PROJECT_NAME}_window PRIVATE
        "-framework AppKit" "-framework Metal" "-framework QuartzCore" "-framework IOSurface")
    install(TARGETS ${PROJECT_NAME}_window RUNTIME DESTINATION bin)
endif()
