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
set(SPU_SOURCES "")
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
        list(LENGTH JOBMOD_LIFTED JOBMOD_COUNT)
        message(STATUS "Lifted SPU jobs: ${JOBMOD_COUNT} module(s)")
        list(APPEND SPU_SOURCES ${JOBMOD_LIFTED} "${CMAKE_CURRENT_SOURCE_DIR}/spu_jobs/jobmods_register.c")
        # [GT6 0168] the car vertex job's cull + pack (module 9039b3cc346b, 0x13D20) as native code; the lifted
        # function calls it first (tools/native_cull_hook.py puts that call in). On by default; GT6_NATIVE_CULL=0 off,
        # GT6_AB=cull for an in-run A/B.
        list(APPEND SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_cull.c")
        list(APPEND SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_smoothmesh.c")
        # [GT6 0171] the job CRT's local-store fill (0x4124 of every module) as one memset; tools/native_fill_hook.py
        # puts the call in. GT6_NATIVE_FILL=1 / GT6_AB=fill.
        list(APPEND SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_fill.c")
        # [GT6 0174] / [GT6 0179] module a8dec1's vertex loop (0x6750) fused into one function by tools/native_a8dec1_hook.py
        # (generated into the lifted module from its own code; the live-lane form by tools/spu_lanes.py); gt6_native_a8dec1.c
        # decides when it may run. On by default; GT6_NATIVE_A8DEC1=0 off, GT6_AB=a8dec1.
        list(APPEND SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_a8dec1.c")
        # [GT6 0210] the curve step loop of graphics job module eb5784355e56 (0x4958, the largest graphics site of exact
        # float fix-ups, [GT6 0180]) as native code; tools/native_eb57_hook.py puts the call in. On by default;
        # GT6_NATIVE_EB57=0 off.
        list(APPEND SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_eb57_4958.c")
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
        list(APPEND SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_aud9318.c")
        # [GT6 0199] the sound-filter biquad (socefilter leaf 0x12DC0) the same way; tools/native_aud12dc0_hook.py.
        # On by default; GT6_NATIVE_AUD12DC0=0 off.
        list(APPEND SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_aud12dc0.c")
        # [GT6 0200] the distortion level loop (socepdidist 0x19CE4) the same way; tools/native_aud19ce4_hook.py.
        # On by default; GT6_NATIVE_AUD19CE4=0 off.
        list(APPEND SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_aud19ce4.c")
        # [GT6 0201] the voice-record packer loop (socisynth 0xB468 / 0xB4D0) as native code; tools/native_audb468_hook.py
        # puts the call at the end of the dispatcher 0xB3E0. On by default; GT6_NATIVE_AUDB468=0 off.
        list(APPEND SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_audb468.c")
        # [GT6 0202] the second engine-sound biquad (socisynth leaf 0x9878) the same way as 0x9318; tools/native_aud9878_hook.py.
        # On by default; GT6_NATIVE_AUD9878=0 off.
        list(APPEND SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_aud9878.c")
        # [GT6 0203] the equaliser block loop (socepdideq 0x5670 in 04c00, 0x1CE70 in its twin 1c400) as native code;
        # tools/native_audeq5670_hook.py puts the call behind the loop label of both modules. On by default; GT6_NATIVE_AUDEQ5670=0 off.
        list(APPEND SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_audeq5670.c")
        # [GT6 0204] the engine-sound voice-decode output stage (socisynth leaf 0x6A80) the same way as 0x9878; tools/native_aud6a80_hook.py.
        # On by default; GT6_NATIVE_AUD6A80=0 off.
        list(APPEND SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_aud6a80.c")
        # [GT6 0205] the engine-sound voice decode (socisynth leaf 0x6500), first half of the same loop; tools/native_aud6500_hook.py.
        # On by default; GT6_NATIVE_AUD6500=0 off.
        list(APPEND SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_aud6500.c")
        # [GT6 0217] the distortion matrix-vector leaf (socepdidist 0x19598), the tap loop that feeds 0x195CC; tools/native_auddist19598_hook.py.
        # On by default; GT6_NATIVE_AUDDIST=0 off. (gt6_native_audtverb8320.c, the reverb 0x8320, is kept out: about 2x only, [GT6 0216].)
        list(APPEND SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_auddist19598.c")
        # [GT6 0222] the engine-sound resampler (socisynth leaf 0x90C4: interpolating 8-tap, 256 samples) as native code; tools/native_aud90c4_hook.py.
        # On by default; GT6_NATIVE_AUD90C4=0 off.
        list(APPEND SPU_SOURCES "${GT6_SRC_DIR}/gt6_native_aud90c4.c")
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
    "${GT6_SRC_DIR}/gt6_shds_scanner.cpp"
    "${GT6_SRC_DIR}/gt6_patch_caves.cpp"
    "${GT6_SRC_DIR}/gt6_menu_engine.cpp"
    ${GT6_MENU_SOURCES}
    ${PS3RECOMP_SCAFFOLD}
    ${HLE_NID_TABLE}
    ${RECOMP_SOURCES}
    ${SPU_SOURCES}
    ${PRX_SOURCES}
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
if(WIN32 AND EXISTS "${GT6_SRC_DIR}/app.rc")
    target_sources(${PROJECT_NAME} PRIVATE "${GT6_SRC_DIR}/app.rc")
endif()
if(WIN32 AND EXISTS "${GT6_SRC_DIR}/app.manifest")
    target_sources(${PROJECT_NAME} PRIVATE "${GT6_SRC_DIR}/app.manifest")
endif()

target_include_directories(${PROJECT_NAME} PRIVATE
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
    target_include_directories(${PROJECT_NAME} PRIVATE "${GT6_SRC_DIR}")
endif()

target_link_libraries(${PROJECT_NAME} PRIVATE
    ps3recomp_runtime
)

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
    target_compile_options(${PROJECT_NAME} PRIVATE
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
elseif(MSVC)
    target_compile_options(${PROJECT_NAME} PRIVATE
        /W3 /wd4100 /wd4244 /wd4267
        /Zc:__cplusplus         # report correct __cplusplus value
        # ppu_recomp.h defines PPU_FENCE, the lowering of the guest's
        # sync/lwsync/eieio/isync, and in C that is <stdatomic.h>. The lifter
        # writes C++ by default, but --single-file writes ppu_recomp.c, and a
        # port that took it would not compile without this. The runtime's own
        # build already carries the same flag for the same reason.
        /experimental:c11atomics
    )
    target_compile_definitions(${PROJECT_NAME} PRIVATE
        _CRT_SECURE_NO_WARNINGS
    )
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
set(_gt6_tuned_targets ${PROJECT_NAME} ps3recomp_runtime)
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
# GT6_PGO (OFF | GEN | USE): profile-guided optimisation. GEN builds the instrumented exe (it writes its counters to
# default_*.profraw in the working directory every 20 s, gt6_pgo.cpp); merge them with llvm-profdata and build again
# with USE and GT6_PGO_DATA=<file.profdata>.
set(GT6_PGO "OFF" CACHE STRING "Profile-guided optimisation: OFF, GEN (instrumented) or USE (optimised with GT6_PGO_DATA)")
set(GT6_PGO_DATA "" CACHE FILEPATH "The merged profile (.profdata) for GT6_PGO=USE")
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
    if(NOT EXISTS "${GT6_PGO_DATA}")
        message(FATAL_ERROR "GT6_PGO=USE needs GT6_PGO_DATA=<file.profdata>")
    endif()
    set(_gt6_pgo_use_targets ${_gt6_tuned_targets})
    if(EXISTS "${PS3RECOMP_DIR}/libs/video/rsx_live_draw.c" AND "${PS3RECOMP_DIR}/libs/video/rsx_live_draw.c" IS_NEWER_THAN "${GT6_PGO_DATA}")
        message(STATUS "PGO: ${GT6_PGO_DATA} is older than rsx_live_draw.c; skipping stale IR-PGO on ps3recomp_runtime (re-run GT6_PGO=GEN to refresh)")
        set(_gt6_pgo_use_targets ${PROJECT_NAME})
    endif()
    foreach(_t ${_gt6_pgo_use_targets})
        target_compile_options(${_t} PRIVATE "/clang:-fprofile-use=${GT6_PGO_DATA}" -Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date -Wno-backend-plugin)
    endforeach()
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
