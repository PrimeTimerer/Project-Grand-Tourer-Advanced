#!/usr/bin/env python3
"""prepare_spu_local_regs.py <work dir> [--no-local-regs] [--all-modules] [--engine-elf FILE]

Lifts the job modules of the equivalence fuzzer (tools/tests/test_spu_local_regs.c) in two shapes each:
  plain  = the batch lifter's own arguments (ps3recomp/tools/lift_jobmods.py --engine-elf --engine-zero-base
           --entry-hints spu_jobs/entry_hints.json): block-sized functions chained by SPU_DIRECT
  merged = the same plus --merge-chunks (big multi-block functions: loops, internal labels, bail-outs)
once WITHOUT --local-regs (ref) and once WITH it (opt):

  <work>/elf/<module>.elf                  the wrapped module image (taken from the engine ELF, read only)
  <work>/ref_<S>_<part>/spu_recomp.{c,h}   symbol prefix ref_<S>_<part>_
  <work>/opt_<S>_<part>/spu_recomp.{c,h}   symbol prefix opt_<S>_<part>_  (+ report.json of that lift)
  <work>/fz_modules.h   table { part, shape, ref register function, opt register function }
  <work>/fz_classes.h   per (module, shape, address) a class bitmask (coverage report of the harness)
  <work>/fz_pre.h       force-included into every lifted source (declares fz_tick, the fuel guard)

The engine ELF is <game.path>/EMAIN.ELF (tools/game_paths.py) unless --engine-elf names another one. Nothing is
written outside <work>; spu_jobs/ is only read (entry_hints.json).
--no-local-regs (bring-up): the opt lifts are made WITHOUT the option too (ref and opt are then the same code).
--all-modules: every job module of the engine ELF instead of the six below, in the plain shape only (the shape the
game is built from): the whole set a regeneration of spu_jobs/ would produce.
With --local-regs the opt lifts also get --keep-ctx-gpr-addrs from tools/spu_local_regs_skip.json (union of its "*"
list and the module's own list), like lift_jobmods.py --keep-ctx-gpr-json.
Environment: SPU_FZ_PYTHON = python used for the lifts (default: this interpreter).
Fails (exit 1) when a module is missing, a lift fails or prints unsupported instructions."""
import hashlib
import json
import os
import re
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
PORT = os.path.normpath(os.path.join(HERE, '..', '..'))
ENGINE_TOOLS = os.path.join(PORT, 'ps3recomp', 'tools')
LIFTER = os.path.join(ENGINE_TOOLS, 'spu_lifter.py')
SKIP_JSON = os.path.join(PORT, 'tools', 'spu_local_regs_skip.json')
PROMOTE_JSON = os.path.join(PORT, 'tools', 'spu_local_regs_promote.json')
ENTRY_HINTS = os.path.join(PORT, 'spu_jobs', 'entry_hints.json')

# 44ed / 9039 / 1143: the three biggest PDI modules; a8dec1: the module with the fused native loop (31 kept blocks);
# fbe88df0b81a: the double-precision module (dfma / dfnms / addx / sfx); eb5784355e56: rchcnt and a hooked function.
PARTS = ['44ed3fe39dae', '9039b3cc346b', '11432aeea989', 'a8dec1c06729', 'fbe88df0b81a', 'eb5784355e56']
SHAPES = [('plain', []), ('merged', ['--merge-chunks'])]
ALL_MODULES = False                    # --all-modules: PARTS becomes every module of the engine ELF, plain shape only
NAMED_PART = '9039b3cc346b'
TRACK_NAMES = ('TRACK_A', 'TRACK_B_LS', 'TRACK_B_PLAIN')
# 0x14548 (optimize_pdi_leaf.py) and the six functions of optimize_pdi_leaves.py
NAMED_ADDRS = [0x14548, 0xC438, 0xC578, 0xC8C8, 0x11E18, 0x12910, 0x13E88]

# NAMED must stay the last class (the harness prints one line per NAMED function and requires compared runs for it)
# TRACK_A / TRACK_B_LS / TRACK_B_PLAIN: the kind of opt text of the V2 lifter (A = declares u128 _rN locals, B_LS = the
# "uint8_t* const _ls" line and ls-only helpers, B_PLAIN = text identical to the ref text); a KEPT function has none of the three.
CLASS_NAMES = ['MATH', 'LS', 'LOOP', 'CONDEXIT', 'CALL', 'BISL', 'RELOAD', 'CHAN', 'RCHCNT', 'PARTIAL', 'IOHL', 'ADDX',
               'DFMA', 'MPYA', 'HALT', 'INTSW', 'RET', 'BAILOUT', 'STOPRESUME', 'KEPT', 'TRACK_A', 'TRACK_B_LS',
               'TRACK_B_PLAIN', 'NAMED']
track_mask = sum(1 << CLASS_NAMES.index(t) for t in ('TRACK_A', 'TRACK_B_LS', 'TRACK_B_PLAIN'))

FUNC_RE = re.compile(r'^void\s+(\w+?)spu_func_([0-9A-Fa-f]{8})\s*\(\s*spu_context\s*\*\s*ctx\s*\)\s*\{\s*$')
MATH_RE = re.compile(r'\bspu_(fa|fs|fm|fma|fms|fnms|shufb|selb|cflts|csflt|rotqby)\(')
LS_RE = re.compile(r'\bspu_ls_(read|write)128\w*\(')
LSANY_RE = re.compile(r'\bspu_ls_(read|write)\w*\(')
CALL_ANY_RE = re.compile(r'\bspu_drain_call\w*\(')
CHAN_RE = re.compile(r'\bspu_(rdch|wrch|rchcnt)\(')
RCHCNT_RE = re.compile(r'\bspu_rchcnt\(')
GOTO_RE = re.compile(r'\bgoto\s+(loc_\w+)')
CONDEXIT_RE = re.compile(r'\bif\s*\(.*\)\s*\{.*\bSPU_(DIRECT|RET)\(')
CALL_RE = re.compile(r'\b\w*spu_func_[0-9A-Fa-f]{8}\(ctx\);[^\n]{0,240}?\bspu_drain_call\w*\(')
BISL_RE = re.compile(r'\bspu_indirect_branch\w*\(ctx\);\s*spu_drain_call\w*\(')
IOHL_RE = re.compile(r'\bspu_iohl\(')
ADDX_RE = re.compile(r'\bspu_(addx|sfx|cgx|bgx)\(')
DFMA_RE = re.compile(r'\bspu_(dfma|dfms|dfnms|dfnma)\(')
MPYA_RE = re.compile(r'\bspu_(mpya|mpyhha|mpyhhau)\(')
RET_RE = re.compile(r'\bSPU_RET(_REG)?\(')
BAILOUT_S = 'if (ctx->int_enable && (ctx->event_status & ctx->event_mask)) {'
STOPRESUME_S = 'if (ctx->status != SPU_STATUS_RUNNING) return;'
HALT_S = 'HALT-ASSERT'
INTSW_S = 'g_spu_intsw'
LOCAL_RE = re.compile(r'\b_r\d+\b')
LOCAL_DECL_RE = re.compile(r'\bu128\s+_r\d+\b')           # Track A: the register locals declared at the top
LS_DECL_RE = re.compile(r'\buint8_t\*\s+const\s+_ls\s*=\s*ctx->ls\s*;')   # Track B with LS calls (and Track A)
GPR_RE = re.compile(r'ctx->gpr\[')


def die(msg):
    sys.stderr.write('prepare_spu_local_regs: ' + msg + '\n')
    sys.exit(1)


def skip_list(part):
    """--keep-ctx-gpr-addrs values of a module from tools/spu_local_regs_skip.json ([] when the file is absent)"""
    if not os.path.isfile(SKIP_JSON):
        return []
    data = json.load(open(SKIP_JSON, encoding='utf-8'))
    out = list(data.get('*', []))
    for k, v in data.items():
        if k != '*' and part in k:
            out += v
    seen, res = set(), []
    for a in out:
        a = '0x%X' % a if isinstance(a, int) else str(a)
        if a not in seen:
            seen.add(a)
            res.append(a)
    return res


def promote_list(part):
    """--promote-addrs values of a module from tools/spu_local_regs_promote.json ([] when absent)"""
    if not os.path.isfile(PROMOTE_JSON):
        return []
    data = json.load(open(PROMOTE_JSON, encoding='utf-8'))
    out = list(data.get('*', []))
    for k, v in data.items():
        if k != '*' and not k.startswith('_') and part in k:
            out += v
    seen, res = set(), []
    for a in out:
        a = '0x%X' % a if isinstance(a, int) else str(a)
        if a not in seen:
            seen.add(a)
            res.append(a)
    return res


def module_args(elf_path):
    """{part: spu_lifter.py arguments} for PARTS: the arguments lift_jobmods.py --engine-elf --engine-zero-base
    --entry-hints gives a module (without -o / --symbol-prefix), its image written to <work>/elf/."""
    sys.path.insert(0, ENGINE_TOOLS)
    import lift_jobmods as L
    from wrap_spu_elf import wrap
    with open(ENTRY_HINTS) as f:
        L.ENTRY_HINTS.update({k: [int(a, 0) if isinstance(a, str) else int(a) for a in v]
                              for k, v in json.load(f).items()})
    elf_dir = os.path.join(WORK, 'elf')
    os.makedirs(elf_dir, exist_ok=True)
    out = {}
    for _, raw in L.find_engine_modules(open(elf_path, 'rb').read(), True):
        entry_off = struct.unpack_from('>I', raw, 0x10)[0]
        name = 'jobmod_%s_e%04X' % (hashlib.sha1(raw).hexdigest()[:12], entry_off)
        part = name.split('_')[1]
        if (not ALL_MODULES and part not in PARTS) or part in out:
            continue
        code_end = L.module_code_end(raw, name)
        if code_end is None:
            die('module %s has no reachable code' % name)
        base = L.BASE
        elf = os.path.join(elf_dir, name + '.elf')
        with open(elf, 'wb') as f:
            f.write(wrap(raw, base=base, entry=base + entry_off))
        args = ['--auto-functions', elf, '--base', hex(base), '--source-name', 'spu_recomp.c',
                '--header-name', 'spu_recomp.h', '--code-end', hex(code_end)]
        inside = L.module_seeds(raw, base) + [hex(a) for a in L.entry_hints(name, raw, base)]
        inside = [a for a in inside if int(a, 0) < code_end]
        if inside:
            args += ['--extra-funcs', ','.join(inside)]
        out[part] = args
    if ALL_MODULES:
        PARTS[:] = list(out)
    missing = [p for p in PARTS if p not in out]
    if missing:
        die('module(s) not found in the engine ELF: ' + ', '.join(missing))
    return out


def lift(job):
    kind, shape, part, extra = job
    name = '%s_%s_%s' % (kind, shape, part)
    out = os.path.join(WORK, name)
    os.makedirs(out, exist_ok=True)
    for f in ('spu_recomp.c', 'spu_recomp.h'):
        p = os.path.join(out, f)
        if os.path.exists(p):
            os.remove(p)
    cmd = [PYTHON, '-X', 'utf8', LIFTER] + MODARGS[part] + ['-o', out, '--symbol-prefix', name + '_'] + extra
    r = subprocess.run(cmd, capture_output=True, text=True, encoding='utf-8', errors='replace')
    bad = None
    if r.returncode != 0:
        bad = 'exit code %d' % r.returncode
    elif 'unsupported instruction' in r.stdout or 'unsupported instruction' in r.stderr:
        bad = 'unsupported instructions printed'
    elif not (os.path.isfile(os.path.join(out, 'spu_recomp.c')) and os.path.isfile(os.path.join(out, 'spu_recomp.h'))):
        bad = 'no output written'
    lr = [ln.strip() for ln in r.stdout.splitlines() if ln.strip().startswith('local regs:')]
    return name, bad, (r.stdout + r.stderr)[-1500:], (lr[0] if lr else '')


def _squash(s):
    return re.sub(r'\s+', ' ', s).strip()


def func_bodies(text, prefix):
    """{addr: body text with the symbol prefix removed} of every lifted function of a source"""
    lines = text.split('\n')
    res = {}
    i, n = 0, len(lines)
    while i < n:
        m = FUNC_RE.match(lines[i].rstrip('\r'))
        if not m:
            i += 1
            continue
        j = i + 1
        while j < n and lines[j].rstrip('\r') != '}':
            j += 1
        res[int(m.group(2), 16)] = '\n'.join(lines[i + 1:j]).replace(prefix, '')
        i = j + 1
    return res


def classify(text, report_fns, kept, named, ref_bodies, prefix, problems):
    """returns {addr: class bitmask} from the C text of the opt source (+ the lifter report for PARTIAL / RELOAD).
    ref_bodies = func_bodies() of the ref source of the same lift: a function that is neither Track A nor ls-only nor
    KEPT must have exactly the ref text (TRACK_B_PLAIN), and a KEPT one too; anything else is added to `problems`."""
    lines = text.split('\n')
    res = {}
    i, n = 0, len(lines)
    bit = {c: 1 << k for k, c in enumerate(CLASS_NAMES)}
    while i < n:
        m = FUNC_RE.match(lines[i].rstrip('\r'))
        if not m:
            i += 1
            continue
        addr = int(m.group(2), 16)
        j = i + 1
        while j < n and lines[j].rstrip('\r') != '}':
            j += 1
        body = lines[i + 1:j]
        i = j + 1
        btxt = '\n'.join(body)
        cls = 0
        has_ls = bool(LSANY_RE.search(btxt))
        has_call = bool(CALL_ANY_RE.search(btxt)) or bool(CALL_RE.search(btxt))
        has_chan = bool(CHAN_RE.search(btxt))
        if MATH_RE.search(btxt) and not has_ls and not has_call and not has_chan:
            cls |= bit['MATH']
        if len(LS_RE.findall(btxt)) >= 4:
            cls |= bit['LS']
        labels = {}
        for k, ln in enumerate(body):
            mm = re.match(r'\s*(loc_\w+)\s*:', ln)
            if mm:
                labels[mm.group(1)] = k
        for k, ln in enumerate(body):
            for g in GOTO_RE.findall(ln):
                if g in labels and labels[g] <= k:
                    cls |= bit['LOOP']
        for k, ln in enumerate(body):
            if CONDEXIT_RE.search(ln):
                cls |= bit['CONDEXIT']
                break
        if CALL_RE.search(btxt):
            cls |= bit['CALL']
        if BISL_RE.search(btxt):
            cls |= bit['BISL']
        if has_chan:
            cls |= bit['CHAN']
        if RCHCNT_RE.search(btxt):
            cls |= bit['RCHCNT']
        if IOHL_RE.search(btxt):
            cls |= bit['IOHL']
        if ADDX_RE.search(btxt):
            cls |= bit['ADDX']
        if DFMA_RE.search(btxt):
            cls |= bit['DFMA']
        if MPYA_RE.search(btxt):
            cls |= bit['MPYA']
        if HALT_S in btxt:
            cls |= bit['HALT']
        if INTSW_S in btxt:
            cls |= bit['INTSW']
        if RET_RE.search(btxt):
            cls |= bit['RET']
        if BAILOUT_S in btxt:
            cls |= bit['BAILOUT']
        if STOPRESUME_S in btxt:
            cls |= bit['STOPRESUME']
        rf = report_fns.get(addr)
        if rf and rf.get('flush_only_loads'):
            cls |= bit['PARTIAL']
        if rf and rf.get('reloads'):
            cls |= bit['RELOAD']
        if addr in kept:
            cls |= bit['KEPT']
        norm = btxt.replace(prefix, '')
        is_a = bool(LOCAL_DECL_RE.search(btxt))
        is_ls = bool(LS_DECL_RE.search(btxt)) and not is_a
        same_as_ref = ref_bodies.get(addr) == norm
        if addr in kept:
            if not same_as_ref:
                problems.append('0x%X KEPT but its text differs from ref' % addr)
        elif is_a:
            cls |= bit['TRACK_A']
        elif is_ls:
            cls |= bit['TRACK_B_LS']
            back = LS_DECL_RE.sub('', norm, count=1)
            back = re.sub(r'\b(spu_ls_\w+?)_ls\(ctx,\s*_ls,\s*', r'\1(ctx, ', back)
            if _squash(back) != _squash(ref_bodies.get(addr, '')):
                problems.append('0x%X ls-only text differs from ref by more than the _ls declaration / helper names' % addr)
        elif same_as_ref:
            cls |= bit['TRACK_B_PLAIN']
        else:
            problems.append('0x%X is no Track A / ls-only / KEPT text and differs from ref' % addr)
        if addr not in ref_bodies:
            problems.append('0x%X has no ref function' % addr)
        if named and addr in NAMED_ADDRS:
            cls |= bit['NAMED']
        if cls:
            res[addr] = cls
    return res


def main():
    global WORK, PYTHON, MODARGS, ALL_MODULES
    argv = sys.argv[1:]
    elf_path = None
    if '--engine-elf' in argv:
        k = argv.index('--engine-elf')
        if k + 1 >= len(argv):
            die('--engine-elf needs a file')
        elf_path = argv[k + 1]
        del argv[k:k + 2]
    args = [a for a in argv if not a.startswith('--')]
    flags = [a for a in argv if a.startswith('--')]
    if len(args) != 1 or any(f not in ('--no-local-regs', '--all-modules') for f in flags):
        die('usage: prepare_spu_local_regs.py <work dir> [--no-local-regs] [--all-modules] [--engine-elf FILE]')
    no_opt = '--no-local-regs' in flags
    ALL_MODULES = '--all-modules' in flags
    if ALL_MODULES:
        SHAPES[:] = [s for s in SHAPES if s[0] == 'plain']
    WORK = os.path.abspath(args[0])
    PYTHON = os.environ.get('SPU_FZ_PYTHON') or sys.executable
    if elf_path is None:
        sys.path.insert(0, os.path.join(PORT, 'tools'))
        import game_paths
        elf_path = str(game_paths.GAME / 'EMAIN.ELF')
    if not os.path.isfile(elf_path):
        die('engine ELF not found')
    os.makedirs(WORK, exist_ok=True)
    MODARGS = module_args(elf_path)

    jobs = []
    for part in PARTS:
        for shape, sflags in SHAPES:
            jobs.append(('ref', shape, part, list(sflags)))
            oflags = list(sflags)
            if not no_opt:
                oflags += ['--local-regs']
                keep = skip_list(part)
                if keep:
                    oflags += ['--keep-ctx-gpr-addrs', ','.join(keep)]
                prom = promote_list(part)
                if prom:
                    oflags += ['--promote-addrs', ','.join(prom)]
            oflags += ['--report', os.path.join(WORK, 'opt_%s_%s' % (shape, part), 'report.json')]
            jobs.append(('opt', shape, part, oflags))
    for j in jobs:                                 # the report directory must exist before the lift starts
        if j[0] == 'opt':
            os.makedirs(os.path.join(WORK, 'opt_%s_%s' % (j[1], j[2])), exist_ok=True)
    fails = []
    with ThreadPoolExecutor(max_workers=max(2, os.cpu_count() or 4)) as ex:
        for name, bad, tail, lr in ex.map(lift, jobs):
            print('lifted %-34s %s%s' % (name, 'FAILED: ' + bad if bad else 'ok', '  [%s]' % lr if lr else ''))
            if bad:
                fails.append((name, bad, tail))
    if fails:
        for name, bad, tail in fails:
            sys.stderr.write('--- %s: %s\n%s\n' % (name, bad, tail))
        die('%d lift(s) failed' % len(fails))

    # fz_pre.h
    with open(os.path.join(WORK, 'fz_pre.h'), 'w', newline='\n') as f:
        f.write('/* generated by prepare_spu_local_regs.py */\n#pragma once\nint fz_tick(void);\n')

    # fz_modules.h
    ent, decl = [], []
    for part in PARTS:
        for shape, _ in SHAPES:
            r = 'ref_%s_%s_spu_recomp_register' % (shape, part)
            o = 'opt_%s_%s_spu_recomp_register' % (shape, part)
            decl.append('void %s(void);\nvoid %s(void);' % (r, o))
            ent.append('    { "%s", "%s", %s, %s },' % (part, shape, r, o))
    with open(os.path.join(WORK, 'fz_modules.h'), 'w', newline='\n') as f:
        f.write('/* generated by prepare_spu_local_regs.py (%s) */\n#pragma once\n' %
                ('bring-up: opt = ref code' if no_opt else 'opt = --local-regs'))
        f.write('#define FZ_BRINGUP %d\n' % (1 if no_opt else 0))
        f.write('\n'.join(decl) + '\n')
        f.write('typedef struct { const char* part; const char* shape; void (*reg_ref)(void); void (*reg_opt)(void); } fz_module;\n')
        f.write('static const fz_module fz_modules[] = {\n' + '\n'.join(ent) + '\n};\n')
        f.write('#define FZ_NMODULES ((int)(sizeof(fz_modules) / sizeof(fz_modules[0])))\n')

    # fz_classes.h
    rows, have_report, promoted_total, differ_total = [], 0, 0, 0
    for part in PARTS:
        for shape, _ in SHAPES:
            d = os.path.join(WORK, 'opt_%s_%s' % (shape, part))
            text = open(os.path.join(d, 'spu_recomp.c'), encoding='utf-8', errors='replace').read()
            fns, kept, lr = {}, set(), None
            rp =os.path.join(d, 'report.json')
            if os.path.isfile(rp):
                rep = json.load(open(rp, encoding='utf-8'))
                lr = rep.get('local_regs')
                if isinstance(lr, dict):
                    have_report += 1
                    promoted_total += int(lr.get('promoted', 0))
                    kept = {int(a) for a in lr.get('kept', [])}
                    for k, v in lr.get('functions', {}).items():
                        fns[int(k, 16)] = v
            if no_opt:
                problems = []
                cl = classify(text, fns, kept, part == NAMED_PART, {}, 'opt_%s_%s_' % (shape, part), problems)
                cl = {a: c & ~track_mask for a, c in cl.items() if c & ~track_mask}
            else:
                rtext = open(os.path.join(WORK, 'ref_%s_%s' % (shape, part), 'spu_recomp.c'), encoding='utf-8', errors='replace').read()
                problems = []
                cl = classify(text, fns, kept, part == NAMED_PART, func_bodies(rtext, 'ref_%s_%s_' % (shape, part)),
                              'opt_%s_%s_' % (shape, part), problems)
                if problems:
                    die('opt_%s_%s: %d function(s) whose text is not what V2 describes, first: %s' %
                        (shape, part, len(problems), '; '.join(problems[:5])))
                # the lifter's own report must agree with the text-based tracks
                if isinstance(lr, dict):
                    nA = sum(1 for c in cl.values() if c & (1 << CLASS_NAMES.index('TRACK_A')))
                    nL = sum(1 for c in cl.values() if c & (1 << CLASS_NAMES.index('TRACK_B_LS')))
                    if (nA != int(lr.get('promoted', -1)) or nL != len(lr.get('ls_only', []))
                                                 or sum(1 for c in cl.values() if c & (1 << CLASS_NAMES.index('KEPT'))) != len(kept)):
                        die('opt_%s_%s: text tracks A=%d ls-only=%d disagree with the lifter report promoted=%s ls_only=%d kept=%d' %
                            (shape, part, nA, nL, lr.get('promoted'), len(lr.get('ls_only', [])), len(kept)))
            for a in sorted(cl):
                rows.append('    { "%s", "%s", 0x%XU, 0x%XU },' % (part, shape, a, cl[a]))
            # V2: a module without a loop function has no _rN locals, but its ls-only functions carry the _ls declaration
            differ_total += bool(LOCAL_DECL_RE.search(text)) or bool(LS_DECL_RE.search(text))
    if not no_opt and (have_report != len(PARTS) * len(SHAPES) or differ_total != have_report or not promoted_total):
        die('the opt lifts are not --local-regs output (report key or promoted text missing)')
    with open(os.path.join(WORK, 'fz_classes.h'), 'w', newline='\n') as f:
        f.write('/* generated by prepare_spu_local_regs.py; class bits derived from the C text of the opt sources%s */\n#pragma once\n' %
                (' + the lifter report (PARTIAL, RELOAD, KEPT)' if have_report else
                 '; no "local_regs" report key: PARTIAL / RELOAD / KEPT stay 0'))
        f.write('#define FZ_NCLASSES %d\n' % len(CLASS_NAMES))
        f.write('#define FZ_PROMOTED_TOTAL %d\n' % promoted_total)
        f.write('static const char* const fz_class_names[FZ_NCLASSES] = { %s };\n' %
                ', '.join('"%s"' % c for c in CLASS_NAMES))
        f.write('typedef struct { const char* part; const char* shape; unsigned addr; unsigned cls; } fz_class_ent;\n')
        f.write('static const fz_class_ent fz_classes[] = {\n' + '\n'.join(rows) + '\n};\n')
        f.write('#define FZ_NCLASSENT ((int)(sizeof(fz_classes) / sizeof(fz_classes[0])))\n')
    print('prepared %d lifts into %s (%s; %d class rows; %d functions promoted in the opt lifts)' %
          (len(jobs), os.path.basename(WORK), 'bring-up, opt without --local-regs' if no_opt else 'opt with --local-regs',
           len(rows), promoted_total))


if __name__ == '__main__':
    main()
