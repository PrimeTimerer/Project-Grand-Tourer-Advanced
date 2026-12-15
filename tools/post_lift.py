"""Run after ppu_lifter.py, before building:  python -X utf8 tools\\post_lift.py recompiled [--trace <hex>,<hex>,...]
Applies the GT6 port's changes to the freshly lifted sources (see gt6_recomp_hooks.h). Safe to run twice.

--trace  (diagnostic) wraps the named guest functions so that EVERY call -- direct calls from lifted code included,
         which GT6_TRACE_FN cannot see -- is logged by gt6_trace_enter / gt6_trace_leave (gt6_host.cpp) when the run
         has GT6_DTRACE=1. The set given replaces the previous one: run without --trace (or with an empty list) to
         remove all wrappers. Only the chunks that change are rewritten, so only those recompile."""
import glob, os, re, sys

RENAME = {                       # lifted body -> name it keeps; the port supplies the original name
    'func_00C61F88': 'func_00C61F88_guest',     # setjmp
    'func_00C620AC': 'func_00C620AC_guest',     # longjmp
    'func_00482914': 'func_00482914_guest',     # the race's driver-change step (a host hook point, gt6_host.cpp)
}
HOOK_INCLUDE = '#include "gt6_recomp_hooks.h"'
# GT6_NO_MLAA (gt6_host.cpp): four guarded sites from the EMAIN 1.22 Disable MLAA patch.
# main.cpp defaults to GPU AA; GT6_AA=spu selects the original job path. Each site occurs exactly once.
CALL = '        ctx->lr = 0x{:08X}; {}(ctx); DRAIN_TRAMPOLINE(ctx);\n'
NOMLAA = [
    (CALL.format(0x008C2008, 'func_00C2FED4'),      # 0x008C2004  copy=1: stage the scene for SPU access
     '        ctx->lr = 0x008C2008; if (!gt6_no_spu_post()) { func_00C2FED4(ctx); DRAIN_TRAMPOLINE(ctx); } /*GT6NOMLAA*/\n'),
    (CALL.format(0x008C2064, 'func_00C2FED4'),      # 0x008C2060  copy=0: submit MLAA, replaced by a GPU scene copy
     '        ctx->lr = 0x008C2064; if (!gt6_no_spu_post()) { func_00C2FED4(ctx); DRAIN_TRAMPOLINE(ctx); }'
     ' else if (gt6_scene_copy_args(ctx)) { func_00C3E050(ctx); DRAIN_TRAMPOLINE(ctx); gt6_scene_copy_done(ctx); } /*GT6NOMLAA*/\n'),
    (CALL.format(0x008C2084, 'func_00C2FD90'),      # 0x008C2080  bl 0xc2fd90   the wait for the job
     '        ctx->lr = 0x008C2084; if (!gt6_no_spu_post()) { func_00C2FD90(ctx); DRAIN_TRAMPOLINE(ctx); } /*GT6NOMLAA*/\n'),
]
# 0x008C3044  beq cr7, 0x8c3084 after lbz r0, 0x31(r31): with no post-process the GPU glare composite always runs.
NOMLAA_BR = re.compile(r'(ctx->gpr\[0\] = vm_read8\(ctx->gpr\[31\] \+ 0x31\);\n[^\n]*\n\s*)'
                       r'if \(\(\(ctx->cr >> 1\) & 1\)\) goto loc_008C3084;\n')
NOMLAA_BR_NEW = r'\1if (((ctx->cr >> 1) & 1) && !gt6_no_spu_post()) goto loc_008C3084; /*GT6NOMLAA*/' + '\n'
nomlaa_done = [0] * (len(NOMLAA) + 1)
TRACE_BLOCK = re.compile(r'/\*GT6TRACE (func_[0-9A-F]{8})\*/.*?/\*GT6TRACE-END\*/\n', re.S)
DOF_DIAG_HEAD = 'void func_008C2970(ppu_context* ctx) {\n'
DOF_DIAG_DECL = 'extern "C" int gt6_diag_skip_dof(ppu_context* ctx);\n'
DOF_DIAG_GUARD = '    if (gt6_diag_skip_dof(ctx)) return; /*GT6_DIAG_DOF*/\n'
dof_diag_done = 0
AUDIO_FLOW_CALL = CALL.format(0x00CB87D8, 'func_00CB59E8')
AUDIO_FLOW_HOOK = '        { extern void gt6_audio_trace_completed(ppu_context*); gt6_audio_trace_completed(ctx); } /*GT6_AUDIO_FLOW*/\n'
audio_flow_done = 0
AUDIO_FIFO_BEGIN = '        { extern void gt6_audio_output_begin(ppu_context*); gt6_audio_output_begin(ctx); } /*GT6_AUDIO_FIFO_BEGIN*/\n'
AUDIO_FIFO_END = '        { extern void gt6_audio_output_complete(ppu_context*); gt6_audio_output_complete(ctx); } /*GT6_AUDIO_FIFO_END*/\n'
audio_fifo_done = 0

FRAME_WAIT_CALL = CALL.format(0x008A8A48, 'func_008A7D5C')
FRAME_WAIT_HOOK = ('        ctx->lr = 0x008A8A48; gt6_render_wait_target(ctx); '
                   'func_008A7D5C(ctx); DRAIN_TRAMPOLINE(ctx); /*GT6_RENDER_WAIT*/\n')
FRAME_TIME_HEAD = 'void func_001F90FC(ppu_context* ctx) {\n'
FRAME_TIME_HOOK = '    gt6_frame_timing_observe(ctx); /*GT6_FRAME_TIMING*/\n'
frame_wait_done = 0
frame_time_done = 0
movie_post_done = 0
movie_clock_done = 0

MOVIE_CLOCK_INCLUDE = '#include "gt6_movie_clock.h"\n'
MOVIE_CLOCK_HOOKS = [
    ('GT6_MOVIE_CLOCK_BEGIN', CALL.format(0x008AC134, 'func_00B10A84'),
     '        gt6_movie_clock_begin((uint32_t)ctx->gpr[29], (uint32_t)ctx->gpr[30], ctx->gpr[28], ctx->gpr[3], (uint32_t)vm_read64(ctx->gpr[1] + 0xB0), (uint32_t)vm_read64(ctx->gpr[1] + 0x98)); /*GT6_MOVIE_CLOCK_BEGIN*/\n'),
    ('GT6_MOVIE_CLOCK_FINISH', 'loc_008AC170:\n',
     '        ctx->gpr[31] = gt6_movie_clock_finish(ctx->gpr[31]); /*GT6_MOVIE_CLOCK_FINISH*/\n'),
    ('GT6_MOVIE_CLOCK_SEEK', 'loc_008AC228:\n',
     '        gt6_movie_clock_seek((uint32_t)ctx->gpr[29], ctx->gpr[27], (uint32_t)ctx->gpr[31], ctx->gpr[0]); /*GT6_MOVIE_CLOCK_SEEK*/\n'),
    ('GT6_MOVIE_CLOCK_PCM', 'loc_008AC84C:\n',
     '        gt6_movie_clock_produce((uint32_t)ctx->gpr[31], (uint32_t)ctx->gpr[27], vm_read32(ctx->gpr[1] + 0x100), (uint32_t)ctx->gpr[6]); /*GT6_MOVIE_CLOCK_PCM*/\n'),
]


def apply_movie_clock(text):
    _, begin_anchor, begin_hook = MOVIE_CLOCK_HOOKS[0]
    previous_begin_hook = ('        gt6_movie_clock_begin((uint32_t)ctx->gpr[29], (uint32_t)ctx->gpr[30], '
                           'ctx->gpr[28], ctx->gpr[3], (uint32_t)vm_read64(ctx->gpr[1] + 0xB0)); /*GT6_MOVIE_CLOCK_BEGIN*/\n')
    if previous_begin_hook in text:
        if text.count(begin_anchor + previous_begin_hook) != 1 or begin_hook in text:
            raise ValueError('ambiguous movie player diagnostic hook migration')
        text = text.replace(begin_anchor + previous_begin_hook, begin_anchor + begin_hook)
    # Earlier diagnostics observed only the split-AU branch. Normal 2048-sample
    # movie AUs use the first 256-sample fragment at 008AC84C.
    _, pcm_anchor, pcm_hook = MOVIE_CLOCK_HOOKS[-1]
    previous_pcm_anchor = 'loc_008AC8D4:\n'
    if previous_pcm_anchor + pcm_hook in text:
        if text.count(previous_pcm_anchor + pcm_hook) != 1 or text.count(pcm_anchor) != 1 or pcm_anchor + pcm_hook in text:
            raise ValueError('ambiguous movie PCM hook migration')
        text = text.replace(previous_pcm_anchor + pcm_hook, previous_pcm_anchor)
        text = text.replace(pcm_anchor, pcm_anchor + pcm_hook)
    counts = [text.count(anchor) for _, anchor, _ in MOVIE_CLOCK_HOOKS]
    markers = [text.count('/*' + name + '*/') for name, _, _ in MOVIE_CLOCK_HOOKS]
    if not any(counts) and not any(markers):
        return text, 0
    if counts != [1] * 4:
        raise ValueError('ambiguous movie clock hook sites')
    if any(markers):
        if markers != [1] * 4 or text.count(MOVIE_CLOCK_INCLUDE) != 1 or any(
                anchor + hook not in text for _, anchor, hook in MOVIE_CLOCK_HOOKS):
            raise ValueError('partial or moved movie clock hooks')
        return text, 4
    text = text.replace('#include "ppu_recomp.h"\n', '#include "ppu_recomp.h"\n' + MOVIE_CLOCK_INCLUDE, 1)
    for _, anchor, hook in MOVIE_CLOCK_HOOKS:
        text = text.replace(anchor, anchor + hook)
    return text, 4

MOVIE_POST_INCLUDE = '#include "gt6_movie_post.h"\n'
MOVIE_POST_BEGIN = '        ctx->gpr[29] = ctx->gpr[9] + (int64_t)(0x200);\nloc_00FD6900:\n'
MOVIE_POST_END = '        if ((!((ctx->cr >> 1) & 1))) goto loc_00FD6930;\n'
MOVIE_POST_BEFORE_OLD = '        gt6_movie_post_before(); /*GT6_MOVIE_POST_BEGIN*/\n'
MOVIE_POST_AFTER_OLD = '        gt6_movie_post_after(); /*GT6_MOVIE_POST_END*/\n'
MOVIE_POST_BEFORE = '        if (gt6_movie_post_before()) goto loc_00FD6950; /*GT6_MOVIE_POST_BEGIN*/\n'
MOVIE_POST_AFTER = 'loc_00FD6950:\n        gt6_movie_post_after(); /*GT6_MOVIE_POST_END*/\n'


def apply_movie_post(text):
    if MOVIE_POST_BEFORE_OLD + MOVIE_POST_BEGIN in text and MOVIE_POST_END + MOVIE_POST_AFTER_OLD in text:
        text = text.replace(MOVIE_POST_BEFORE_OLD, MOVIE_POST_BEFORE).replace(MOVIE_POST_END + MOVIE_POST_AFTER_OLD, MOVIE_POST_END + MOVIE_POST_AFTER)
    markers = [text.count('/*GT6_MOVIE_POST_BEGIN*/'), text.count('/*GT6_MOVIE_POST_END*/')]
    if any(markers):
        if markers != [1, 1] or text.count(MOVIE_POST_INCLUDE) != 1 or \
                MOVIE_POST_BEFORE + MOVIE_POST_BEGIN not in text or MOVIE_POST_END + MOVIE_POST_AFTER not in text:
            raise ValueError('partial or moved movie postprocess hooks')
        return text, 2
    if MOVIE_POST_BEGIN not in text and MOVIE_POST_END not in text:
        return text, 0
    if text.count(MOVIE_POST_BEGIN) != 1 or text.count(MOVIE_POST_END) != 1:
        raise ValueError('ambiguous movie postprocess hooks')
    text = text.replace('#include "ppu_recomp.h"\n', '#include "ppu_recomp.h"\n' + MOVIE_POST_INCLUDE, 1)
    text = text.replace(MOVIE_POST_BEGIN, MOVIE_POST_BEFORE + MOVIE_POST_BEGIN)
    text = text.replace(MOVIE_POST_END, MOVIE_POST_END + MOVIE_POST_AFTER)
    return text, 2


def apply_frame_timing(text):
    """One logical wait call has two overlapping lifted entry bodies."""
    wait_count = text.count(FRAME_WAIT_HOOK)
    time_count = text.count(FRAME_TIME_HEAD + FRAME_TIME_HOOK)
    if text.count('/*GT6_RENDER_WAIT*/') != wait_count:
        raise ValueError('moved or partial render wait hook')
    if text.count('/*GT6_FRAME_TIMING*/') != time_count:
        raise ValueError('moved or partial frame timing hook')
    wait_original = text.count(FRAME_WAIT_CALL)
    if wait_count and wait_original:
        raise ValueError('partially patched render wait')
    text = text.replace(FRAME_WAIT_CALL, FRAME_WAIT_HOOK)
    if not time_count:
        time_count = text.count(FRAME_TIME_HEAD)
        text = text.replace(FRAME_TIME_HEAD, FRAME_TIME_HEAD + FRAME_TIME_HOOK)
    return text, wait_count + wait_original, time_count


def apply_audio_fifo(text):
    markers = [text.count('/*GT6_AUDIO_FIFO_BEGIN*/'), text.count('/*GT6_AUDIO_FIFO_END*/')]
    sequence = AUDIO_FLOW_CALL + AUDIO_FLOW_HOOK
    patched = AUDIO_FIFO_BEGIN + sequence + AUDIO_FIFO_END
    if any(markers):
        if markers != [1, 1] or text.count(patched) != 1:
            raise ValueError('partial or moved SGX FIFO hooks')
        return text, 2
    count = text.count(sequence)
    if count > 1:
        raise ValueError('ambiguous SGX submission hook')
    return (text.replace(sequence, patched), 2) if count else (text, 0)

BGM_TRACE_DECL = 'extern "C" void gt6_bgm_diag_trace(ppu_context* ctx, unsigned stage);\n'
BGM_TRACE_HEAD = re.compile(r'^void func_00CC29A8(?:_guest)?\(ppu_context\* ctx\) \{\n', re.M)
BGM_TRACE_CALLS = (
    (1, 0x00CC2A20, 'func_00CBBDE0'),
    (2, 0x00CC2BCC, 'func_00CC7E5C'),
    (3, 0x00CC2F50, 'func_00CAF668'),
    (4, 0x00CC3010, 'func_00CCBD24'),
    (5, 0x00CC2A4C, 'func_00CCBD24'),
)
bgm_trace_done = 0

def bgm_hook(stage):
    return f'        gt6_bgm_diag_trace(ctx, {stage}); /*GT6_BGM_TRACE_{stage}*/\n'

def apply_bgm_trace(text):
    """Observe codec start without changing guest state; reject partial patches."""
    heads = list(BGM_TRACE_HEAD.finditer(text))
    if not heads:
        if '/*GT6_BGM_TRACE_' in text:
            raise ValueError('BGM trace markers without target body')
        return text, 0
    if len(heads) != 1:
        raise ValueError('ambiguous CC29A8 body')
    existing = [text.count(f'/*GT6_BGM_TRACE_{stage}*/') for stage in range(6)]
    if any(existing):
        if existing != [1]*6 or text.count(BGM_TRACE_DECL) != 1:
            raise ValueError('partial BGM trace patch')
        if heads[0].group() + bgm_hook(0) not in text:
            raise ValueError('BGM entry marker moved')
        for stage, lr, function in BGM_TRACE_CALLS:
            call = f'        ctx->lr = 0x{lr:08X}; {function}(ctx); DRAIN_TRAMPOLINE(ctx);\n'
            if call + bgm_hook(stage) not in text:
                raise ValueError(f'BGM stage {stage} moved')
        return text, 6
    text = text[:heads[0].start()] + BGM_TRACE_DECL + text[heads[0].start():]
    text = BGM_TRACE_HEAD.sub(lambda m: m.group() + bgm_hook(0), text)
    for stage, lr, function in BGM_TRACE_CALLS:
        call = f'        ctx->lr = 0x{lr:08X}; {function}(ctx); DRAIN_TRAMPOLINE(ctx);\n'
        if text.count(call) != 1:
            raise ValueError(f'expected exactly one BGM stage {stage} call')
        text = text.replace(call, call + bgm_hook(stage))
    return text, 6

FILE_HEAD = re.compile(r'^void func_00CAF668(?:_guest)?\(ppu_context\* ctx\) \{\n', re.M)
FILE_DECL = ('extern "C" int gt6_sgx_file_handle_is_pointer(ppu_context*);\n'
             'extern "C" void gt6_bgm_diag_trace(ppu_context*, unsigned);\n')
FILE_CALL = '        ctx->lr = 0x00CAF7D4; ps3_indirect_call(ctx); DRAIN_TRAMPOLINE(ctx);\n'
FILE_HOOK = '        gt6_bgm_diag_trace(ctx, 6); /*GT6_BGM_FILE_RETURN*/\n'
FILE_BRANCH = '        if (((ctx->cr >> 3) & 1)) goto loc_00CAF8C0;\n'
FILE_BRANCH_NEW = '        if (((ctx->cr >> 3) & 1) && !gt6_sgx_file_handle_is_pointer(ctx)) goto loc_00CAF8C0; /*GT6_SGX_FILE_HANDLE*/\n'
bgm_file_done = 0


def apply_bgm_file_handle(text):
    """Keep the known custom callback's valid high guest pointers as handles."""
    heads = list(FILE_HEAD.finditer(text))
    markers = [text.count('/*GT6_BGM_FILE_RETURN*/'), text.count('/*GT6_SGX_FILE_HANDLE*/')]
    if not heads:
        if any(markers):
            raise ValueError('file markers without CAF668 body')
        return text, 0
    if len(heads) != 1:
        raise ValueError('ambiguous CAF668 body')
    if any(markers):
        if (markers != [1, 1] or text.count(FILE_DECL) != 1 or
                FILE_CALL + FILE_HOOK not in text or FILE_BRANCH_NEW not in text):
            raise ValueError('partial or moved file-handle patch')
        return text, 2
    if text.count(FILE_CALL) != 1 or text.count(FILE_BRANCH) != 1:
        raise ValueError('file hook/branch count mismatch')
    pos = heads[0].start()
    text = text[:pos] + FILE_DECL + text[pos:]
    text = text.replace(FILE_CALL, FILE_CALL + FILE_HOOK).replace(FILE_BRANCH, FILE_BRANCH_NEW)
    return text, 2


# GT6_SPURS_SPUS=<5..8> (gt6_host.cpp): the SPU count of the game's own SPURS instance. The boot code asks for five
# (0x008B07B0 `li r3,5`), the helper it calls clamps the request to five (0x00AF2C2C `li r4,5`), and every job list
# is added through func_00B31A00 with a priority table and a maximum contention made for five. The three places
# ask the port; with the switch unset it answers five and leaves the workload attribute alone.
SPURS_ASK_OLD = ('        ctx->gpr[3] = (int64_t)(int32_t)(5);\n'
                 '        ctx->lr = 0x008B07B8; func_00AF2B84(ctx); DRAIN_TRAMPOLINE(ctx);\n')
SPURS_ASK_NEW = ('        { extern int gt6_spurs_spus(void); ctx->gpr[3] = (int64_t)(int32_t)gt6_spurs_spus(); } /*GT6_SPURS_ASK*/\n'
                 '        ctx->lr = 0x008B07B8; func_00AF2B84(ctx); DRAIN_TRAMPOLINE(ctx);\n')
SPURS_CLAMP_OLD = '        ctx->gpr[4] = (int64_t)(int32_t)(5);\nloc_00AF2C30:\n'
SPURS_CLAMP_NEW = ('        { extern int gt6_spurs_spus(void); ctx->gpr[4] = (int64_t)(int32_t)gt6_spurs_spus(); } /*GT6_SPURS_CLAMP*/\n'
                   'loc_00AF2C30:\n')
SPURS_LIST_CALL = '        ctx->lr = 0x00B31AE0; func_010BF920(ctx); DRAIN_TRAMPOLINE(ctx);\n'
SPURS_LIST_HOOK = '        { extern void gt6_spurs_joblist(ppu_context*); gt6_spurs_joblist(ctx); } /*GT6_SPURS_JOBLIST*/\n'
SPURS_RULES = ((SPURS_ASK_OLD, SPURS_ASK_NEW, '/*GT6_SPURS_ASK*/'), (SPURS_CLAMP_OLD, SPURS_CLAMP_NEW, '/*GT6_SPURS_CLAMP*/'),
               (SPURS_LIST_CALL, SPURS_LIST_CALL + SPURS_LIST_HOOK, '/*GT6_SPURS_JOBLIST*/'))
spurs_done = 0


# [GT6 0143] func_00C8CD90, the fix-up of a generated course's pack (the "crs/<name>.pwy" courses: Circuito de la
# Sierra, tracks from the course maker). Its first test, 0x00C8CDB8 cmpw r0, r3 / bgt, asks whether the pack's base
# field (still an offset) lies below the pack's own address - as SIGNED numbers. On the console the game's heap starts
# at 0x40000000; here it starts at 0x80000000 (sys_memory.c: the mapper steps over the runtime's own windows), an
# address that is negative as a signed number, so the test said "done already" and no pointer of the pack was fixed.
# The two addresses are compared as what they are (unsigned): the same answer as on the console for every address
# below 0x80000000. GT6_CRS_RELOC=game keeps the game's own comparison (gt6_host.cpp: gt6_crs_reloc_signed).
CRS_RELOC_HEAD = 'void func_00C8CD90(ppu_context* ctx) {\n'
CRS_RELOC_DECL = 'extern "C" int gt6_crs_reloc_signed(void);\n'
CRS_RELOC_TAIL = (' uint32_t cr_val = ((a < b) ? 8 : (a > b) ? 4 : 2) | ((ctx->xer >> 31) & 1u);'
                  ' ctx->cr = (ctx->cr & ~(0xFu << 0)) | (cr_val << 0); }')
CRS_RELOC_BRANCH = '\n        if (((ctx->cr >> 2) & 1)) goto loc_00C8CEC0;\n'
CRS_RELOC_OLD = ('        { int64_t a = (int32_t)ctx->gpr[0]; int64_t b = (int32_t)ctx->gpr[3];'
                 + CRS_RELOC_TAIL + CRS_RELOC_BRANCH)
CRS_RELOC_NEW = ('        { const int s = gt6_crs_reloc_signed();'
                 ' int64_t a = s ? (int64_t)(int32_t)ctx->gpr[0] : (int64_t)(uint32_t)ctx->gpr[0];'
                 ' int64_t b = s ? (int64_t)(int32_t)ctx->gpr[3] : (int64_t)(uint32_t)ctx->gpr[3];'
                 + CRS_RELOC_TAIL + ' /*GT6_CRS_RELOC*/' + CRS_RELOC_BRANCH)
crs_reloc_done = 0


def apply_crs_reloc(text):
    if '/*GT6_CRS_RELOC*/' in text:
        if text.count(CRS_RELOC_NEW) != 1 or text.count(CRS_RELOC_DECL + CRS_RELOC_HEAD) != 1:
            raise ValueError('partial or moved /*GT6_CRS_RELOC*/')
        return text, 1
    if CRS_RELOC_HEAD not in text:
        return text, 0
    if text.count(CRS_RELOC_OLD) != 1:
        raise ValueError('GT6_CRS_RELOC: the comparison of func_00C8CD90 was not found exactly once')
    text = text.replace(CRS_RELOC_OLD, CRS_RELOC_NEW).replace(CRS_RELOC_HEAD, CRS_RELOC_DECL + CRS_RELOC_HEAD)
    return text, 1


# [GT6 0145] func_001F90FC, the race scene's update, decides the frame interval of the scene every time it runs:
# 0x001F9468 li r0, 1 (a race) / 0x001F9470 li r0, 2 (a replay, the scenes before and after a race, the replay camera
# while driving), stored to the graphics root + 0x1C. Everything of the game reads that word - the VBlank the frame
# waits for, the VBlank it is shown at, and whether the 2D layer is drawn in a frame. [GT6 0133] moved only the wait's
# target and left the word at 2: the picture came every VBlank, but the game went on taking the scene for a half-rate
# one and drew its panels and menus in some frames only. Both values now pass gt6_scene_interval (gt6_frame_timing.h),
# which records the game's choice and may answer 1 for 2. The two lines are the lifter's --insn-patches forms.
SCENE_INTERVAL_HEAD = 'void func_001F90FC(ppu_context* ctx) {\n'
SCENE_INTERVAL_DECL = 'extern "C" int gt6_scene_interval(int game);\n'
SCENE_INTERVAL_RULES = [
    ('if (g_gt6p_unlock_fps) { ctx->gpr[0] = (int64_t)(int32_t)(0); } else { ctx->gpr[0] = (int64_t)(int32_t)(%d); }  /* insn patch 0x%08X:' % (v, a),
     'if (g_gt6p_unlock_fps) { (void)gt6_scene_interval(%d); ctx->gpr[0] = (int64_t)(int32_t)(0); } else { ctx->gpr[0] = (int64_t)(int32_t)gt6_scene_interval(%d); /*GT6_SCENE_INTERVAL*/ }  /* insn patch 0x%08X:' % (v, v, a),
     'if (g_gt6p_unlock_fps) { ctx->gpr[0] = (int64_t)(int32_t)(0); } else { ctx->gpr[0] = (int64_t)(int32_t)gt6_scene_interval(%d); /*GT6_SCENE_INTERVAL*/ }  /* insn patch 0x%08X:' % (v, a))
    for v, a in ((1, 0x001F9468), (2, 0x001F9470))]
# [GT6 0273] Issue #18: func_005F0DB0 (Adhoc/menu FrameInterval setter at 0x005F0E3C) also writes
# *(DAT_016ED698 + 0x1C) directly; route it through gt6_scene_interval() so 60 FPS pacing never
# split-brains across menu/loading transitions.
SCENE_INTERVAL_ADHOC_HEAD = 'void func_005F0DB0(ppu_context* ctx) {\n'
SCENE_INTERVAL_ADHOC_OLD = ('        ctx->lr = 0x005F0E3C; ps3_indirect_call(ctx); DRAIN_TRAMPOLINE(ctx);\n'
                            '        vm_write32(ctx->gpr[30] + 0x1C, ctx->gpr[3]);\n')
SCENE_INTERVAL_ADHOC_NEW = ('        ctx->lr = 0x005F0E3C; ps3_indirect_call(ctx); DRAIN_TRAMPOLINE(ctx);\n'
                            '        vm_write32(ctx->gpr[30] + 0x1C, (uint64_t)(int64_t)gt6_scene_interval((int)(int32_t)ctx->gpr[3])); /*GT6_SCENE_INTERVAL*/\n')
scene_interval_done = 0


def apply_scene_interval(text):
    total = 0
    if SCENE_INTERVAL_HEAD in text:
        n = 0
        for old, new, prev in SCENE_INTERVAL_RULES:
            if new in text:
                n += 1
            elif text.count(prev) == 1:
                text = text.replace(prev, new)
                n += 1
            elif text.count(old) == 1:
                text = text.replace(old, new)
                n += 1
        if n != 2:
            raise ValueError('GT6_SCENE_INTERVAL: the two interval values of func_001F90FC were not both found')
        if SCENE_INTERVAL_DECL + SCENE_INTERVAL_HEAD not in text:
            text = text.replace(SCENE_INTERVAL_HEAD, SCENE_INTERVAL_DECL + SCENE_INTERVAL_HEAD)
        total += n
    if SCENE_INTERVAL_ADHOC_HEAD in text:
        if SCENE_INTERVAL_ADHOC_NEW in text:
            total += 1
        elif text.count(SCENE_INTERVAL_ADHOC_OLD) == 1:
            text = text.replace(SCENE_INTERVAL_ADHOC_OLD, SCENE_INTERVAL_ADHOC_NEW)
            total += 1
        else:
            raise ValueError('GT6_SCENE_INTERVAL: the interval write of func_005F0DB0 was not found exactly once')
        if SCENE_INTERVAL_DECL + SCENE_INTERVAL_ADHOC_HEAD not in text:
            text = text.replace(SCENE_INTERVAL_ADHOC_HEAD, SCENE_INTERVAL_DECL + SCENE_INTERVAL_ADHOC_HEAD)
    return text, total


# [GT6 0275] Issue #73: dynamic SmoothMesh LOD budget & floor protection.
# Restore the game's original frame interval (2) for the I/H budget denominator in both
# func_001FB828 (global/Showroom, 0x016D1340) and func_0021927C (scene/Race, Q+0x344),
# and apply gt6_smooth_lod_clamp() after each update (default full PS3 tessellation,
# GT6_SMOOTH_LOD=auto restores dynamic scaling with the corrected budget).
SMOOTH_LOD_DECL = ('extern "C" int gt6_smooth_lod_interval(int interval);\n'
                   'extern "C" void gt6_smooth_lod_clamp(uint32_t ea, int kind);\n')
SMOOTH_LOD_SPECS = [
    ('void func_001FB828(ppu_context* ctx) {\n',
     'loc_001FB940:\n        ctx->gpr[0] = (int64_t)(int32_t)ctx->gpr[31];\n',
     'loc_001FB940:\n        ctx->gpr[0] = (int64_t)(int32_t)gt6_smooth_lod_interval((int)(int32_t)ctx->gpr[31]); /*GT6_SMOOTH_LOD_IV*/\n',
     'loc_001FB9D8:\n',
     'loc_001FB9D8:\n        gt6_smooth_lod_clamp((uint32_t)(ctx->gpr[28] + 0x84), 0); /*GT6_SMOOTH_LOD_CLAMP*/\n'),
    ('void func_0021927C(ppu_context* ctx) {\n',
     'loc_00219468:\n        ctx->gpr[0] = (int64_t)(int32_t)ctx->gpr[26];\n',
     'loc_00219468:\n        ctx->gpr[0] = (int64_t)(int32_t)gt6_smooth_lod_interval((int)(int32_t)ctx->gpr[26]); /*GT6_SMOOTH_LOD_IV*/\n',
     'loc_002194E4:\n',
     'loc_002194E4:\n        gt6_smooth_lod_clamp((uint32_t)ctx->gpr[27], 1); /*GT6_SMOOTH_LOD_CLAMP*/\n'),
]
smooth_lod_done = 0


def apply_smooth_lod(text):
    total = 0
    for head, iv_old, iv_new, cl_old, cl_new in SMOOTH_LOD_SPECS:
        if head not in text:
            continue
        if iv_new in text:
            total += 1
        elif text.count(iv_old) == 1:
            text = text.replace(iv_old, iv_new)
            total += 1
        else:
            raise ValueError('GT6_SMOOTH_LOD: interval anchor not found once in ' + head.strip())
        if cl_new in text:
            total += 1
        elif text.count(cl_old) == 1:
            text = text.replace(cl_old, cl_new)
            total += 1
        else:
            raise ValueError('GT6_SMOOTH_LOD: clamp anchor not found once in ' + head.strip())
        if SMOOTH_LOD_DECL + head not in text:
            text = text.replace(head, SMOOTH_LOD_DECL + head)
    return text, total


def apply_spurs_spus(text):
    n = 0
    for old, new, mark in SPURS_RULES:
        if mark in text:
            if text.count(mark) != 1 or text.count(new) != 1:
                raise ValueError('partial or moved ' + mark)
            n += 1
        elif old in text:
            if text.count(old) != 1:
                raise ValueError('ambiguous ' + mark)
            text = text.replace(old, new)
            n += 1
    return text, n


# Issue #17: canonicalize GT6 sound stream lwmutex acquisition order to B (stream+8) -> A (0x01713300).
# Seven stream methods acquire B -> A; only func_0090B288 (also duplicated in overlapping func_0090B278)
# and func_0090ACAC acquired A -> B with zero intervening memory accesses, causing an AB-BA deadlock under
# concurrent host PPU thread scheduling (e.g. pause audio fade vs sound worker).
SND_LOCK_B288_OLD = (
    '        ctx->lr = 0x0090B2F8; func_00B03998(ctx); DRAIN_TRAMPOLINE(ctx);\n'
    '        ctx->gpr[3] = ctx->gpr[22] | ctx->gpr[22];\n'
    '        ctx->gpr[20] = ctx->gpr[24] | ctx->gpr[24];\n'
    '        ctx->lr = 0x0090B304; func_00B03998(ctx); DRAIN_TRAMPOLINE(ctx);\n'
)
SND_LOCK_B288_NEW = (
    '        ctx->gpr[3] = ctx->gpr[22] | ctx->gpr[22]; /*GT6_SND_LOCK_ORDER*/\n'
    '        ctx->lr = 0x0090B304; func_00B03998(ctx); DRAIN_TRAMPOLINE(ctx);\n'
    '        ctx->gpr[3] = ctx->gpr[26] | ctx->gpr[26];\n'
    '        ctx->gpr[20] = ctx->gpr[24] | ctx->gpr[24];\n'
    '        ctx->lr = 0x0090B2F8; func_00B03998(ctx); DRAIN_TRAMPOLINE(ctx);\n'
)
SND_LOCK_ACAC_OLD = (
    '        ctx->gpr[9] = (int64_t)(int32_t)((uint32_t)0x171 << 16);\n'
    '        ctx->gpr[28] = ctx->gpr[9] + (int64_t)(0x3300);\n'
    '        ctx->gpr[3] = ctx->gpr[28] | ctx->gpr[28];\n'
    '        ctx->lr = 0x0090AF68; func_00B03998(ctx); DRAIN_TRAMPOLINE(ctx);\n'
    '        ctx->gpr[0] = ctx->gpr[24] + (int64_t)(8);\n'
    '        ctx->gpr[27] = ppc_rldicl(ctx->gpr[0], 0, 32);\n'
    '        ctx->gpr[3] = ctx->gpr[27] | ctx->gpr[27];\n'
    '        ctx->lr = 0x0090AF78; func_00B03998(ctx); DRAIN_TRAMPOLINE(ctx);\n'
)
SND_LOCK_ACAC_NEW = (
    '        ctx->gpr[9] = (int64_t)(int32_t)((uint32_t)0x171 << 16); /*GT6_SND_LOCK_ORDER*/\n'
    '        ctx->gpr[28] = ctx->gpr[9] + (int64_t)(0x3300);\n'
    '        ctx->gpr[0] = ctx->gpr[24] + (int64_t)(8);\n'
    '        ctx->gpr[27] = ppc_rldicl(ctx->gpr[0], 0, 32);\n'
    '        ctx->gpr[3] = ctx->gpr[27] | ctx->gpr[27];\n'
    '        ctx->lr = 0x0090AF78; func_00B03998(ctx); DRAIN_TRAMPOLINE(ctx);\n'
    '        ctx->gpr[3] = ctx->gpr[28] | ctx->gpr[28];\n'
    '        ctx->lr = 0x0090AF68; func_00B03998(ctx); DRAIN_TRAMPOLINE(ctx);\n'
)
SND_LOCK_RULES = (
    (SND_LOCK_B288_OLD, SND_LOCK_B288_NEW),
    (SND_LOCK_ACAC_OLD, SND_LOCK_ACAC_NEW),
)
snd_lock_order_done = 0


def apply_sound_stream_lock_order(text):
    matched = 0
    for old, new in SND_LOCK_RULES:
        already = text.count(new)
        pending = text.count(old)
        if already and pending:
            raise ValueError('partially patched /*GT6_SND_LOCK_ORDER*/')
        if pending:
            text = text.replace(old, new)
            matched += pending
        else:
            matched += already
    if text.count('/*GT6_SND_LOCK_ORDER*/') != matched:
        raise ValueError('moved or partial /*GT6_SND_LOCK_ORDER*/')
    return text, matched


args = sys.argv[1:]
trace = set()
if '--trace' in args:
    i = args.index('--trace')
    trace = {f'func_{int(x, 16):08X}' for x in args[i + 1].split(',') if x.strip()} if i + 1 < len(args) else set()
    del args[i:i + 2]
d = args[0]
if trace & set(RENAME):
    raise SystemExit('setjmp/longjmp are hooked already; they cannot be traced this way')

done = {k: 0 for k in RENAME}
traced = set()
tail_calls = []
for p in sorted(glob.glob(os.path.join(d, 'ppu_recomp_*.cpp'))):
    t = open(p, encoding='utf-8').read()
    o = t
    for a, b in RENAME.items():
        if f'void {b}(ppu_context* ctx) {{' in t:
            done[a] += 1
        elif f'void {a}(ppu_context* ctx) {{' in t:
            t = t.replace(f'void {a}(ppu_context* ctx) {{', f'void {b}(ppu_context* ctx) {{')
            done[a] += 1
    for k, (a, b) in enumerate(NOMLAA):
        if a in t:
            t = t.replace(a, b)
            nomlaa_done[k] += 1
        elif b in t:
            nomlaa_done[k] += 1
    if '&& !gt6_no_spu_post()) goto loc_008C3084; /*GT6NOMLAA*/' in t:
        nomlaa_done[-1] += 1
    else:
        t, n = NOMLAA_BR.subn(NOMLAA_BR_NEW, t)
        nomlaa_done[-1] += n
    # Diagnostic whole-command bypass, before any guest stack/register write.
    # Existing DoF option guards may still submit this command in its other mode.
    if '/*GT6_DIAG_DOF*/' in t:
        dof_diag_done += t.count('/*GT6_DIAG_DOF*/')
    elif DOF_DIAG_HEAD in t:
        t = t.replace(DOF_DIAG_HEAD, DOF_DIAG_DECL + DOF_DIAG_HEAD + DOF_DIAG_GUARD)
        dof_diag_done += 1
    # Trace wrappers: drop the ones no longer wanted, add the new ones.
    if '/*GT6_AUDIO_FLOW*/' in t:
        audio_flow_done += t.count('/*GT6_AUDIO_FLOW*/')
    elif AUDIO_FLOW_CALL in t:
        t = t.replace(AUDIO_FLOW_CALL, AUDIO_FLOW_CALL + AUDIO_FLOW_HOOK)
        audio_flow_done += 1
    t, audio_fifo_count = apply_audio_fifo(t)
    audio_fifo_done += audio_fifo_count
    t, frame_wait_count, frame_time_count = apply_frame_timing(t)
    frame_wait_done += frame_wait_count
    frame_time_done += frame_time_count
    t, movie_post_count = apply_movie_post(t)
    movie_post_done += movie_post_count
    t, movie_clock_count = apply_movie_clock(t)
    movie_clock_done += movie_clock_count
    t, bgm_count = apply_bgm_trace(t)
    bgm_trace_done += bgm_count
    t, bgm_file_count = apply_bgm_file_handle(t)
    bgm_file_done += bgm_file_count
    t, spurs_count = apply_spurs_spus(t)
    spurs_done += spurs_count
    t, crs_reloc_count = apply_crs_reloc(t)
    crs_reloc_done += crs_reloc_count
    t, scene_interval_count = apply_scene_interval(t)
    scene_interval_done += scene_interval_count
    t, smooth_lod_count = apply_smooth_lod(t)
    smooth_lod_done += smooth_lod_count
    t, snd_lock_count = apply_sound_stream_lock_order(t)
    snd_lock_order_done += snd_lock_count
    for m in list(TRACE_BLOCK.finditer(t)):
        f = m.group(1)
        if f not in trace:
            t = t.replace(m.group(0), '').replace(f'void {f}_guest(ppu_context* ctx) {{', f'void {f}(ppu_context* ctx) {{')
        else:
            traced.add(f)
    for f in sorted(trace - traced):
        head = f'void {f}(ppu_context* ctx) {{'
        if head in t:
            wrap = (f'/*GT6TRACE {f}*/\nvoid {f}_guest(ppu_context* ctx);\n'
                    f'void {f}(ppu_context* ctx) {{ gt6_trace_enter(0x{f[5:]}u, ctx); {f}_guest(ctx); gt6_trace_leave(0x{f[5:]}u, ctx); }}\n'
                    f'/*GT6TRACE-END*/\n')
            t = t.replace(head, wrap + f'void {f}_guest(ppu_context* ctx) {{')
            traced.add(f)
    # A host setjmp must run in a frame that is still alive at the longjmp: a call site that is a tail call
    # (`{ func_00C61F88(ctx); return; }`) or a trampoline would set it up in a frame that returns at once.
    for m in re.finditer(r'^.*func_00C61F88\b(?!_guest).*$', t, re.M):
        s = m.group(0).strip()
        if not re.match(r'^ctx->lr = 0x[0-9A-F]{8}; func_00C61F88\(ctx\); DRAIN_TRAMPOLINE\(ctx\);$', s) and '"func_00C61F88"' not in s:
            tail_calls.append(f'{os.path.basename(p)}: {s[:140]}')
    if t != o:
        open(p, 'w', encoding='utf-8', newline='').write(t)
        print('patched', os.path.basename(p))
h = os.path.join(d, 'ppu_recomp.h')
t = open(h, encoding='utf-8').read()
if HOOK_INCLUDE not in t:
    open(h, 'a', encoding='utf-8', newline='').write('\n/* GT6 port (tools/post_lift.py) */\n' + HOOK_INCLUDE + '\n')
    print('patched ppu_recomp.h')
for a, n in done.items():
    if n != 1:
        raise SystemExit(f'{a}: expected exactly one lifted body, found {n}')
if nomlaa_done != [1] * len(nomlaa_done):
    raise SystemExit(f'GT6_NO_MLAA: each of the four places must be found exactly once, found {nomlaa_done}')
if dof_diag_done != 1:
    raise SystemExit(f'GT6_DIAG_SKIP_DOF: expected exactly one command guard, found {dof_diag_done}')
if audio_flow_done != 1:
    raise SystemExit(f'GT6_AUDIO_FLOW: expected exactly one completion hook, found {audio_flow_done}')
if audio_fifo_done != 2:
    raise SystemExit(f'GT6_AUDIO_FIFO: expected exactly one begin/end pair, found {audio_fifo_done}')
if frame_wait_done != 2 or frame_time_done != 1:
    raise SystemExit(f'GT6_FRAME_TIMING: expected two wait copies and one time hook, '
                     f'found {frame_wait_done} / {frame_time_done}')
if movie_post_done != 2:
    raise SystemExit(f'GT6_MOVIE_POST: expected one begin/end pair, found {movie_post_done}')
if movie_clock_done != 4:
    raise SystemExit(f'GT6_MOVIE_CLOCK: expected four sites, found {movie_clock_done}')
if bgm_trace_done != 6:
    raise SystemExit(f'GT6_BGM_TRACE: expected exactly six start hooks, found {bgm_trace_done}')
if bgm_file_done != 2:
    raise SystemExit(f'GT6_SGX_FILE_HANDLE: expected callback hook and branch, found {bgm_file_done}')
if spurs_done != 3:
    raise SystemExit(f'GT6_SPURS_SPUS: expected the request, the clamp and the job list hook once each, found {spurs_done}')
if crs_reloc_done != 1:
    raise SystemExit(f'GT6_CRS_RELOC: expected the one comparison of func_00C8CD90, found {crs_reloc_done}')
if scene_interval_done != 3:
    raise SystemExit(f'GT6_SCENE_INTERVAL: expected the three interval sites (func_001F90FC x2 + func_005F0DB0), found {scene_interval_done}')
if smooth_lod_done != 4:
    raise SystemExit(f'GT6_SMOOTH_LOD: expected four SmoothMesh LOD sites (func_001FB828 x2 + func_0021927C x2), found {smooth_lod_done}')
if snd_lock_order_done != 3:
    raise SystemExit(f'GT6_SND_LOCK_ORDER: expected three lock-order sites (func_0090B288 x2 + func_0090ACAC), found {snd_lock_order_done}')
if trace - traced:
    raise SystemExit('not lifted function entries: ' + ', '.join(sorted(trace - traced)))
if tail_calls:
    print('WARNING: setjmp call sites that are not plain calls (the host setjmp frame would not survive):')
    for s in tail_calls:
        print('  ', s)
from trainer_post_lift import apply_trainer
apply_trainer(d)
print('post_lift: ok' + (f' (tracing {", ".join(sorted(traced))})' if traced else ''))
