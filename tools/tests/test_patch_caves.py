r"""[GT6 0213] AlexHaust's cave patches (BCES01893 1.22): the hand-written handlers of gt6_patch_caves.cpp against the caves' own PowerPC
instructions.

  python -X utf8 tools\tests\test_patch_caves.py <patch.yml>      (run without -I: it imports tools\rpcs3_patches.py)
  <patch.yml> = an RPCS3 install's patches\imported_patch.yml with AlexHaust's patches for BCES01893 (or GT6_PATCH_YML)

The cave words are read from the (read only) patch file; a small PowerPC interpreter runs them on random registers and memory. The same
start state is given to the harness (tools\tests\patch_caves_main.cpp = the real gt6_patch_caves.cpp on a flat guest memory, built by
build_patch_caves.cmd); registers and memory the cave leaves must be the same. No game, no guest code except the cave words.
"""
import os, random, re, struct, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE)))
import rpcs3_patches as R

PATCH = sys.argv[1] if len(sys.argv) > 1 else os.environ.get("GT6_PATCH_YML", "")
if not PATCH:
    sys.exit("usage: test_patch_caves.py <imported_patch.yml of an RPCS3 install> (or set GT6_PATCH_YML)")
EXE = os.path.join(os.environ.get("TEMP", "."), "patch_caves_test.exe")
M64, M32 = (1 << 64) - 1, (1 << 32) - 1
CAVE_BASE = 0x01900000   # where the interpreter pretends the cave is (relative branches only)


def s16(x): return x - 0x10000 if x & 0x8000 else x
def s32(x): x &= M32; return x - (1 << 32) if x & 0x80000000 else x
def s64(x): x &= M64; return x - (1 << 64) if x & (1 << 63) else x
def rotl32(x, n): x &= M32; n &= 31; return ((x << n) | (x >> (32 - n))) & M32 if n else x
def mask(mb, me):                      # IBM bit numbering, 64 bit
    m = 0
    i = mb
    while True:
        m |= 1 << (63 - i)
        if i == me: break
        i = (i + 1) % 64
    return m


def f32r(x):
    """a double rounded to single precision (the product of two singles is exact in a double, so this is one rounding)"""
    return struct.unpack(">f", struct.pack(">f", x))[0]


def fmadds(a, b, c):
    """a * b + c rounded once to single precision (the fused multiply-add)"""
    import fractions, math
    if not all(math.isfinite(v) for v in (a, b, c)): return f32r(a * b + c)
    x = fractions.Fraction(a) * fractions.Fraction(b) + fractions.Fraction(c)
    if x == 0: return 0.0
    sg = -1 if x < 0 else 1; x = abs(x)
    e = x.numerator.bit_length() - x.denominator.bit_length()
    while fractions.Fraction(2) ** e > x: e -= 1
    while fractions.Fraction(2) ** (e + 1) <= x: e += 1
    q = fractions.Fraction(2) ** (max(e, -126) - 23)
    n = x / q; fl = n.numerator // n.denominator; rem = n - fl
    if rem > fractions.Fraction(1, 2) or (rem == fractions.Fraction(1, 2) and fl % 2): fl += 1
    return sg * float(fl * q)


class Mem:
    def __init__(self): self.b = {}; self.touched = set()
    def rd(self, a, n): return int.from_bytes(bytes(self.b.get((a + i) & M32, 0) for i in range(n)), "big")
    def wr(self, a, n, v):
        for i, c in enumerate(v.to_bytes(n, "big")): self.b[(a + i) & M32] = c; self.touched.add((a + i) & M32)


class Cpu:
    def __init__(self, mem): self.r = [0] * 32; self.f = [0.0] * 32; self.cr = [0] * 8; self.lr = 0; self.m = mem; self.calls = []; self.so = 0
    def setcr(self, f, lt, gt, eq, un=0): self.cr[f] = (lt << 3) | (gt << 2) | (eq << 1) | un
    def crbit(self, bi): return (self.cr[bi // 4] >> (3 - bi % 4)) & 1


def load_caves(patch_title):
    """-> list of caves {site, words: [(kind, value)]} in the patch file order: kind 'w' = an instruction word, 'bl' = a call to an absolute address"""
    patches, anchors = R.read_patches(PATCH)
    p = [q for q in patches if q["title"] == patch_title and q["author"].lower() == "alexhaust"][0]
    caves = []
    for kind, a, b, _n in R.expand(p["lines"], anchors):
        if kind == "calloc": caves.append({"site": int(a, 0), "words": []})
        elif kind == "be32" and caves and int(a, 0) == 0: caves[-1]["words"].append(("w", int(b, 0)))
        elif kind == "jumpl" and caves and int(a, 0) == 0: caves[-1]["words"].append(("bl", int(b, 0)))
    return caves


def run_cave(cpu, words, stubs, max_steps=2000):
    """words: [('w', insn) | ('bl', abs target)]; each takes 4 bytes; ends when the pc leaves the cave (falls off the end or blr to a magic lr)."""
    n = len(words); pc = 0; steps = 0
    END_LR = 0x7FFFFFF0
    cpu.lr = END_LR
    while pc < n:
        steps += 1
        assert steps < max_steps, "cave runs away"
        kind, w = words[pc]
        here = CAVE_BASE + 4 * pc
        if kind == "bl":
            cpu.lr = here + 4
            stubs.get(w, lambda c: (_ for _ in ()).throw(AssertionError("call to %X" % w)))(cpu); cpu.calls.append(w)
            pc += 1; continue
        op = w >> 26; rt = (w >> 21) & 31; ra = (w >> 16) & 31; rb = (w >> 11) & 31; d = w & 0xFFFF
        r, m = cpu.r, cpu.m
        nxt = pc + 1
        if op == 14: r[rt] = (s16(d) + (r[ra] if ra else 0)) & M64                       # addi / li
        elif op == 15: r[rt] = ((s16(d) << 16) + (r[ra] if ra else 0)) & M64             # addis / lis
        elif op == 24: r[ra] = r[rt] | d                                                  # ori
        elif op == 7: r[rt] = (s64(r[ra]) * s16(d)) & M64                                 # mulli
        elif op == 21:                                                                    # rlwinm
            sh = (w >> 11) & 31; mb = (w >> 6) & 31; me = (w >> 1) & 31
            rot = rotl32(r[rt], sh); rot64 = (rot << 32) | rot
            r[ra] = rot64 & mask(mb + 32, me + 32)
        elif op == 30 and ((w >> 2) & 7) == 0:                                            # rldicl
            sh = ((w >> 11) & 31) | ((w & 2) << 4); mb = ((w >> 6) & 31) | (w & 0x20)
            rot = ((r[rt] << sh) | (r[rt] >> (64 - sh))) & M64 if sh else r[rt]
            r[ra] = rot & mask(mb, 63)
        elif op == 31:
            xo = (w >> 1) & 0x3FF
            if xo == 444: r[ra] = r[rt] | r[rb]                                            # or / mr
            elif xo == 40: r[rt] = (r[rb] - r[ra]) & M64                                   # subf
            elif xo == 266: r[rt] = (r[ra] + r[rb]) & M64                                  # add
            elif xo == 954: r[ra] = ((r[rt] & 0xFF) - 0x100 if r[rt] & 0x80 else r[rt] & 0xFF) & M64   # extsb
            elif xo == 0:                                                                   # cmpw
                a, b = s32(r[ra]), s32(r[rb]); f = (w >> 23) & 7; cpu.setcr(f, a < b, a > b, a == b)
            elif xo == 32:                                                                  # cmplw
                a, b = r[ra] & M32, r[rb] & M32; f = (w >> 23) & 7; cpu.setcr(f, a < b, a > b, a == b)
            elif xo == 339 and ((w >> 11) & 0x3FF) == 0x100: r[rt] = cpu.lr                    # mflr
            elif xo == 467 and ((w >> 11) & 0x3FF) == 0x100: cpu.lr = r[rt]                    # mtlr
            else: raise AssertionError("op31 xo %d at %08X" % (xo, w))
        elif op == 11: a = s32(r[ra]); f = (w >> 23) & 7; cpu.setcr(f, a < s16(d), a > s16(d), a == s16(d))   # cmpwi
        elif op == 10: a = r[ra] & M32; f = (w >> 23) & 7; cpu.setcr(f, a < d, a > d, a == d, cpu.so)           # cmplwi (the SO bit of XER is copied in)
        elif op == 32: r[rt] = m.rd((r[ra] if ra else 0) + s16(d), 4)       # lwz
        elif op == 34: r[rt] = m.rd((r[ra] if ra else 0) + s16(d), 1)                      # lbz
        elif op == 42: r[rt] = s16(m.rd((r[ra] if ra else 0) + s16(d), 2)) & M64           # lha
        elif op == 36: m.wr((r[ra] if ra else 0) + s16(d), 4, r[rt] & M32)                 # stw
        elif op == 58 and (w & 3) == 0: r[rt] = m.rd(r[ra] + s16(d & 0xFFFC), 8)           # ld
        elif op == 62 and (w & 3) in (0, 1):                                               # std / stdu
            ea = r[ra] + s16(d & 0xFFFC); m.wr(ea, 8, r[rt])
            if (w & 3) == 1: r[ra] = ea & M64
        elif op == 48: cpu.f[rt] = struct.unpack(">f", m.rd((r[ra] if ra else 0) + s16(d), 4).to_bytes(4, "big"))[0]   # lfs
        elif op == 63 and ((w >> 1) & 0x3FF) == 72: cpu.f[rt] = cpu.f[rb]                  # fmr
        elif op == 63 and ((w >> 1) & 0x3FF) == 264: cpu.f[rt] = abs(cpu.f[rb])            # fabs
        elif op == 63 and ((w >> 1) & 0x3FF) == 40: cpu.f[rt] = -cpu.f[rb]                 # fneg
        elif op == 59 and ((w >> 1) & 0x1F) == 25: cpu.f[rt] = f32r(cpu.f[ra] * cpu.f[(w >> 6) & 31])   # fmuls
        elif op == 59 and ((w >> 1) & 0x1F) == 20: cpu.f[rt] = f32r(cpu.f[ra] - cpu.f[rb])             # fsubs
        elif op == 59 and ((w >> 1) & 0x1F) == 29: cpu.f[rt] = fmadds(cpu.f[ra], cpu.f[(w >> 6) & 31], cpu.f[rb])   # fmadds
        elif op == 52: m.wr((r[ra] if ra else 0) + s16(d), 4, struct.unpack(">I", struct.pack(">f", cpu.f[rt]))[0])   # stfs
        elif op == 63 and ((w >> 1) & 0x3FF) == 0:                                         # fcmpu
            a, b = cpu.f[ra], cpu.f[rb]; f = (w >> 23) & 7
            if a != a or b != b: cpu.setcr(f, 0, 0, 0, 1)
            else: cpu.setcr(f, a < b, a > b, a == b)
        elif op == 16:                                                                     # bc (no link)
            bo = rt; bi = ra; bd = s16(w & 0xFFFC)
            take = cpu.crbit(bi) == 1 if bo == 12 else cpu.crbit(bi) == 0 if bo == 4 else None
            assert take is not None, "bo %d" % bo
            if take: nxt = pc + bd // 4
        elif op == 18:                                                                     # b / bl
            off = w & 0x03FFFFFC; off = off - (1 << 26) if off & (1 << 25) else off
            if w & 1:
                cpu.lr = here + 4; tgt = here + off
                if tgt - CAVE_BASE not in range(0, 4 * n): raise AssertionError("bl out of the cave")
                cpu.callstack = getattr(cpu, "callstack", []) + [pc + 1]; nxt = (tgt - CAVE_BASE) // 4
            else:
                tgt = here + off
                if tgt - CAVE_BASE not in range(0, 4 * n): nxt = n          # b END: leaves the cave
                else: nxt = (tgt - CAVE_BASE) // 4
        elif op == 19 and (w & 0x7FF) == 0x020 and (w >> 21) & 31 == 20:                   # blr
            cs = getattr(cpu, "callstack", [])
            if cs: nxt = cs.pop()
            else: nxt = n
        else: raise AssertionError("op %d word %08X not handled" % (op, w))
        pc = nxt
    return cpu


# ---------------------------------------------------------------- the harness
class Harness:
    def __init__(self): self.lines = []
    def reset(self): self.lines = ["RESET"]
    def w32(self, a, v): self.lines.append("W32 %x %x" % (a, v & M32))
    def w16(self, a, v): self.lines.append("W16 %x %x" % (a, v & 0xFFFF))
    def w8(self, a, v): self.lines.append("W8 %x %x" % (a, v & 0xFF))
    def reg(self, i, v): self.lines.append("R %x %x" % (i, v & M64))
    def fpr(self, i, v): self.lines.append("F %x %r" % (i, v))
    def cr(self, v): self.lines.append("CR %x" % (v & M32))
    def xer(self, v): self.lines.append("XER %x" % (v & M32))
    def sw(self, i, v): self.lines.append("SW %x %x" % (i, v))   # 0 glare, 1 smoke, 2 wheel, 3 aspect, 4 chase on, 5 chase milli, 6 roof on, 7 roof milli
    def site(self, a): self.lines.append("SITE %x" % a)
    def snap(self, a, n): self.lines.append("SNAP %x %x" % (a, n))
    def log(self): self.lines.append("LOG")
    def run(self):
        self.lines.append("END")
        out = subprocess.run([EXE], input="\n".join(self.lines) + "\n", capture_output=True, text=True, timeout=60).stdout.split("\n")
        res = {"R": [0] * 32, "F": {}, "W": [], "SNAP": {}, "NOSITE": 0, "CR": 0}
        for ln in out:
            t = ln.split()
            if not t: continue
            if t[0] == "R": res["R"][int(t[1])] = int(t[2], 16)
            elif t[0] == "F": res["F"][int(t[1])] = struct.unpack(">d", int(t[2], 16).to_bytes(8, "big"))[0] if False else struct.unpack("<d", int(t[2], 16).to_bytes(8, "little"))[0]
            elif t[0] == "W": res["W"].append((int(t[1], 16), int(t[2]), int(t[3], 16)))
            elif t[0] == "CR": res["CR"] = int(t[1], 16)
            elif t[0] == "SNAP": res["SNAP"][int(t[1], 16)] = int(t[2], 16)
            elif t[0] == "NOSITE": res["NOSITE"] += 1
        return res
    @staticmethod
    def final_mem(res):
        mem = {}
        for a, n, v in res["W"]:
            for i, c in enumerate(v.to_bytes(n, "big")): mem[a + i] = c
        return mem


fails = []
def check(name, cond, what=""):
    if not cond: fails.append(name + " " + what); print("FAIL", name, what)


def setup_both(h, cpu, regs, mem_words):
    h.reset()
    for i, v in regs.items(): h.reg(i, v); cpu.r[i] = v & M64
    for a, v in mem_words.items(): h.w32(a, v); cpu.m.wr(a, 4, v & M32)
    cpu.m.touched.clear()          # (only what the cave itself writes counts)


# ---------------------------------------------------------------- 1. glare
def test_glare():
    caves = load_caves("Bloom/Glare Resolution Scale Fix")
    assert len(caves) == 1 and caves[0]["site"] == 0x8C9900 and len(caves[0]["words"]) == 5
    rnd = random.Random(1)
    for k in range(300):
        regs = {8: rnd.choice([rnd.getrandbits(32), rnd.randrange(0, 5000), 0xFFFFFFFE, 0xFFFFFFFF, rnd.getrandbits(64)]),
                10: rnd.choice([rnd.getrandbits(32), rnd.randrange(0, 5000), 0xFFFFFFFD, rnd.getrandbits(64)])}
        cpu = Cpu(Mem()); h = Harness(); setup_both(h, cpu, regs, {})
        cpu.f[11] = 3.5
        run_cave(cpu, caves[0]["words"], {})
        h.sw(0, 1); h.site(0x8C9900); res = h.run()
        check("glare r8", res["R"][8] == cpu.r[8], "%x: %x != %x" % (regs[8], res["R"][8], cpu.r[8]))
        check("glare r10", res["R"][10] == cpu.r[10], "%x: %x != %x" % (regs[10], res["R"][10], cpu.r[10]))
        check("glare f0", cpu.f[0] == 3.5)
    h = Harness(); h.reset(); h.reg(8, 270); h.reg(10, 270); h.site(0x8C9900); res = h.run()          # switch off: nothing changes
    check("glare off", res["R"][8] == 270 and res["R"][10] == 270)
    h = Harness(); h.reset(); h.reg(8, 480); h.reg(10, 270); h.sw(0, 1); h.site(0x8C9900); res = h.run()
    print("glare: 480 x 270 level ->", res["R"][8], "x", res["R"][10])


# ---------------------------------------------------------------- 2. smoke
def smoke_cave():
    return load_caves("Smoke and Dust Resolution Scale Fix")


def test_smoke():
    caves = smoke_cave()
    assert [c["site"] for c in caves] == [0x44838, 0x215A48, 0x4D0418] and all(len(c["words"]) == 34 for c in caves), [len(c["words"]) for c in caves]
    pairs = {0x44838: (0x44834, 0x44838), 0x215A48: (0x215A44, 0x215A48), 0x4D0418: (0x4D0414, 0x4D0418)}
    rnd = random.Random(2)
    A2, X, W, STK = 0x00800000, 0x00810000, 0x00820000, 0x00F00000
    for k in range(400):
        case = rnd.randrange(8)       # which test fails: 0 arg2 chain ends, ... 7 = all good
        pitch = 0x1000 if case >= 3 or rnd.random() < 0.3 else rnd.choice([0x800, 0x1800, 0xC00, 0])
        ctl3 = 0x00101000 if case >= 5 else rnd.choice([0x00100800, 0x00101000 + 0x400, 0, 0x00301000])
        # r4 -> a cell holding A2; [A2 + 8] = X (0 in case 0); [X + 0x30] = W (0 in case 1); W's pitch and CONTROL3
        r4 = 0x00805000
        mem = {r4: A2, A2 + 8: (X if case != 0 else 0), X + 0x30: (W if case != 1 else 0), W + 0x30: pitch, W + 0x84: ctl3}
        for ci, cave in enumerate(caves):
            pre_site, post_site = pairs[cave["site"]]
            regs = {1: STK, 3: rnd.getrandbits(32), 4: r4, 9: rnd.getrandbits(32), 10: rnd.getrandbits(32), 0: rnd.getrandbits(32),
                    29: 0xAAAA0001, 30: 0xAAAA0002, 31: 0xAAAA0003}
            cpu = Cpu(Mem()); h = Harness(); setup_both(h, cpu, regs, mem)
            call = {}
            def renderer(c):
                call["pitch"] = c.m.rd(W + 0x30, 4); call["ctl3"] = c.m.rd(W + 0x84, 4)
                call["r0"], call["r9"], call["r10"], call["r3"], call["r4"] = c.r[0], c.r[9], c.r[10], c.r[3], c.r[4]
                c.r[3] = 0x77; c.r[9] = 0x11; c.r[10] = 0x22                           # the callee's own clobber
            run_cave(cpu, [("w", x) if kd == "w" else (kd, x) for kd, x in cave["words"]], {0x4D6088: renderer})
            h.sw(1, 1); h.log(); h.site(pre_site)
            h.snap(W + 0x30, 4); h.snap(W + 0x84, 4)
            h.site(post_site)
            res = h.run()
            check("smoke pitch at call", res["SNAP"][W + 0x30] == call["pitch"], "case %d %x %x" % (case, res["SNAP"][W + 0x30], call["pitch"]))
            check("smoke ctl3 at call", res["SNAP"][W + 0x84] == call["ctl3"], "case %d" % case)
            fm = Harness.final_mem(res)
            # after the call: the stock values are back (the cave puts them back; the handler restores them when it changed them)
            check("smoke restored pitch", cpu.m.rd(W + 0x30, 4) == pitch, "case %d" % case)
            check("smoke restored ctl3", cpu.m.rd(W + 0x84, 4) == ctl3, "case %d" % case)
            if (W + 0x30) in fm:
                check("smoke handler restored pitch", int.from_bytes(bytes(fm[W + 0x30 + i] for i in range(4)), "big") == pitch)
                check("smoke handler restored ctl3", int.from_bytes(bytes(fm[W + 0x84 + i] for i in range(4)), "big") == ctl3)
            changed = (call["pitch"] != pitch)
            check("smoke changed only when all tests pass", changed == (case >= 2 and pitch == 0x1000 and ctl3 == 0x00101000), "case %d pitch %x ctl3 %x" % (case, pitch, ctl3))
            check("smoke r29..r31 kept", cpu.r[29] == 0xAAAA0001 and cpu.r[30] == 0xAAAA0002 and cpu.r[31] == 0xAAAA0003)
    # the registers the callee sees (r0 / r9 / r10 as the cave leaves them) = the pre hook's, for the all-good path and one early exit
    for case, expect in ((7, "good"), (1, "w0")):
        pitch = 0x1000; ctl3 = 0x00101000; r4 = 0x00805000
        mem = {r4: A2, A2 + 8: X, X + 0x30: (W if case == 7 else 0), W + 0x30: pitch, W + 0x84: ctl3}
        cave = caves[0]; regs = {1: STK, 3: 5, 4: r4, 9: 0x99, 10: 0x98, 0: 0x97, 29: 1, 30: 2, 31: 3}
        cpu = Cpu(Mem()); h = Harness(); setup_both(h, cpu, regs, mem); call = {}
        def renderer(c): call.update(r0=c.r[0], r9=c.r[9], r10=c.r[10], r3=c.r[3], r4=c.r[4])
        run_cave(cpu, cave["words"], {0x4D6088: renderer})
        h.sw(1, 1); h.site(0x44834)
        h.lines.append("END_PRE")
        # a second script that stops after the pre part, to read the registers
        h2 = Harness(); h2.lines = h.lines[:h.lines.index("END_PRE")]; res = h2.run()
        check("smoke call regs " + expect, (res["R"][0], res["R"][9], res["R"][10], res["R"][3], res["R"][4]) ==
              (call["r0"], call["r9"], call["r10"], call["r3"], call["r4"]), "%s vs %s" % ((res["R"][0], res["R"][9], res["R"][10]), (call["r0"], call["r9"], call["r10"])))
    # the plain replacements: lis/addi -> r9, li r5,2
    patches, anchors = R.read_patches(PATCH)
    p = [q for q in patches if q["title"] == "Smoke and Dust Resolution Scale Fix" and q["author"].lower() == "alexhaust"][0]
    words = {int(a, 0): int(b, 0) for kd, a, b, _ in R.expand(p["lines"], anchors) if kd == "be32" and int(a, 0) < R.CODE_END and int(a, 0) != 0}
    for hi, lo, site in ((0x4D6634, 0x4D6638, 0x4D6638), (0x4D67B4, 0x4D67BC, 0x4D67BC)):
        cpu = Cpu(Mem()); cpu.r[9] = 0x1234
        run_cave(cpu, [("w", words[hi]), ("w", words[lo])], {})
        h = Harness(); h.reset(); h.reg(9, 0x1234); h.sw(1, 1); h.site(site); res = h.run()
        check("smoke table r9 %X" % site, res["R"][9] == cpu.r[9], "%x != %x" % (res["R"][9], cpu.r[9]))
    for site in (0x4E4D34, 0x4E4D48):
        cpu = Cpu(Mem()); run_cave(cpu, [("w", words[site])], {})
        h = Harness(); h.reset(); h.sw(1, 1); h.site(site); res = h.run()
        check("smoke sampler r5 %X" % site, res["R"][5] == cpu.r[5] == 2)
    h = Harness(); h.reset(); h.reg(9, 0x1234); h.reg(5, 1); h.site(0x4D6638); h.site(0x4E4D34); res = h.run()
    check("smoke off: nothing changes", res["R"][9] == 0x1234 and res["R"][5] == 1)


# ---------------------------------------------------------------- 3. wheel
def test_wheel():
    caves = load_caves("Disable Steering Wheel Rendering")
    assert [c["site"] for c in caves] == [0x3E1E94, 0x3E1ABC, 0x44DD5C], [hex(c["site"]) for c in caves]
    names = [0x113A240, 0x113A220, 0x113A230, 0x113A200, 0x113A210]
    rnd = random.Random(3)
    STK, MODEL, KEYS, EXTM, JOINTS = 0x00F00000, 0x00900000, 0x00910000, 0x00920000, 0x00930000
    def f32bits(): return struct.unpack(">I", struct.pack(">f", rnd.uniform(-5, 5)))[0]
    for k in range(200):
        mem = {MODEL + 0x9C: KEYS}
        table, expect_idx = {}, {}
        for i, nm in enumerate(names):
            if rnd.random() < 0.2: table[nm] = 0; continue        # no such key
            key = rnd.randrange(0, 30)
            rec = KEYS + 0x80 * key
            idx = rnd.choice([rnd.randrange(0, 10), -1, rnd.randrange(0, 10)])
            mem[rec + 0x08] = 0x12340000 | (idx & 0xFFFF)          # +0xA = the low half of the word at +8
            table[nm] = rec
            for j in range(3): mem[JOINTS + 0x20 * key + 0x10 + 4 * j] = f32bits()
        for i, nm in enumerate(names): mem[0x01700000 + 8 * i] = nm; mem[0x01700000 + 8 * i + 4] = table[nm]
        for ci in (0, 1):
            pre, post = (0x3E1E90, 0x3E1E94) if ci == 0 else (0x3E1AB8, 0x3E1ABC)
            regs = {1: STK, 31: MODEL, 30: EXTM, 5: JOINTS, 3: 7, 4: 8, 27: 0x55, 28: 0x66, 29: 0x77}
            cpu = Cpu(Mem()); h = Harness(); setup_both(h, cpu, regs, mem)
            def key_finder(c):
                nm = c.r[4] & M32; rec = 0
                for i in range(0x20):
                    if c.m.rd(0x01700000 + 8 * i, 4) == nm and nm: rec = c.m.rd(0x01700000 + 8 * i + 4, 4)
                c.r[3] = rec
            run_cave(cpu, caves[ci]["words"], {0x8DF57C: lambda c: None, 0x8DE974: key_finder})
            h.sw(2, 1); h.log(); h.site(pre); h.reg(5, 0xDEAD); h.site(post); res = h.run()
            # the matrices: every byte the cave wrote outside its own stack frame
            cave_w = {a: cpu.m.b[a] for a in cpu.m.touched if not (STK - 0x400 <= a < STK + 0x400)}
            got = Harness.final_mem(res)
            check("wheel cave %d bytes written" % ci, sorted(cave_w) == sorted(a for a in got if not (STK - 0x400 <= a < STK + 0x400)),
                  "cave %d bytes, handler %d bytes" % (len(cave_w), len(got)))
            check("wheel cave %d values" % ci, all(got.get(a) == v for a, v in cave_w.items()))
            check("wheel cave %d regs kept" % ci, res["R"][31] == MODEL and res["R"][30] == EXTM and res["R"][1] == STK and res["R"][5] == 0xDEAD)
    # cave 3: the steering entry's rest rotation
    for k in range(300):
        e = rnd.choice([rnd.randrange(-128, 128), 0, 5, -1])
        r31 = rnd.choice([(e * 0x48) & M32, rnd.getrandbits(32), (e * 0x48 + 0x48) & M32, ((e * 0x48) & M32) | (rnd.getrandbits(32) << 32 if rnd.random() < 0.3 else 0)])
        regs = {27: 0x00940000, 31: r31, 5: rnd.getrandbits(32), 0: 0xEE}
        cpu = Cpu(Mem()); h = Harness(); setup_both(h, cpu, regs, {})
        cpu.m.wr(0x00940004, 1, e & 0xFF); h.w8(0x00940004, e & 0xFF)
        before = cpu.r[5]
        run_cave(cpu, caves[2]["words"], {0x3C6840: lambda c: None})
        h.sw(2, 1); h.site(0x44DD58); res = h.run()
        check("wheel cave 3 r5", res["R"][5] == cpu.r[5], "e=%d r31=%x: %x != %x" % (e, r31, res["R"][5], cpu.r[5]))
        check("wheel cave 3 r0", res["R"][0] == cpu.r[0])
    h = Harness(); h.reset(); h.reg(5, 0x1000); h.reg(27, 0x00940000); h.reg(31, 0); h.site(0x44DD58); res = h.run()   # switch off
    check("wheel off", res["R"][5] == 0x1000)


# ---------------------------------------------------------------- 4. aspect
def test_aspect():
    caves = load_caves("Aspect Ratio")
    assert len(caves) == 1 and caves[0]["site"] == 0x8A615C
    # the cave ends by falling out; its blt/bgt jump to the first word after it
    rnd = random.Random(4)
    for milli in (2333, 2400, 3556, 5333, 1778, 1333, 1600):
        for f1 in (1.0, 1.69, 1.6999, 1.70, 1.7, 1.75, 16 / 9, 1.85, 1.8501, 1.86, 2.4, 0.0, float("nan"), float("inf"), -3.0, rnd.uniform(1.6, 1.9)):
            cpu = Cpu(Mem()); h = Harness(); h.reset()
            cpu.r[1] = 0x00F00000; cpu.m.wr(0x00F00080, 8, 0x1234)
            chosen = struct.unpack(">f", struct.pack(">f", milli / 1000.0))[0]
            cpu.m.wr(0x01550880, 4, struct.unpack(">I", struct.pack(">f", milli / 1000.0))[0])
            cpu.m.wr(0x01550884, 4, struct.unpack(">I", struct.pack(">f", 1.70))[0])
            cpu.m.wr(0x01550888, 4, struct.unpack(">I", struct.pack(">f", 1.85))[0])
            cpu.f[1] = f1
            # the first word of the cave is the original `ld r0,0x80(r1)`, the rest as given
            run_cave(cpu, caves[0]["words"], {})
            h.reg(1, 0x00F00000); h.fpr(1, f1); h.sw(3, milli); h.site(0x8A615C); res = h.run()
            a, b = cpu.f[1], res["F"][1]
            check("aspect milli=%d f1=%r" % (milli, f1), (a != a and b != b) or a == b, "%r != %r" % (b, a))
    h = Harness(); h.reset(); h.fpr(1, 16 / 9); h.site(0x8A615C); res = h.run()
    check("aspect off", res["F"][1] == 16 / 9)



# ---------------------------------------------------------------- 5. chase / roof-hood rotation  [GT6 0223]
def fbits_(x): return struct.unpack(">I", struct.pack(">f", x))[0]
def bits_f(u): return struct.unpack(">f", struct.pack(">I", u & M32))[0]
def is_nan_word(u): return (u & 0x7F800000) == 0x7F800000 and (u & 0x007FFFFF) != 0
def same_f(a, b): return (a != a and b != b) or a == b
def cr_of(cpu):
    v = 0
    for f in range(8): v |= cpu.cr[f] << ((7 - f) * 4)
    return v


def rot_stubs():
    """the same fakes as func_00BB8C80 / func_00BB85C4 / func_002D4FF8 in patch_caves_main.cpp"""
    def rot(c):
        a = c.r[3] & M32
        c.m.wr(a, 4, fbits_(c.f[1])); c.m.wr(a + 4, 4, (a ^ 0xA5A5A5A5) & M32); c.m.wr(a + 8, 4, 0x11); c.m.wr(a + 12, 4, 0x22)
        c.r[0], c.r[9], c.r[10], c.r[11] = 0x1234, 0x5678, 0x9ABC, 0x1357; c.f[0], c.f[2], c.f[12], c.f[13] = 7.5, 8.5, 9.5, 10.5
    def mul(c):
        a, b = c.r[3] & M32, c.r[4] & M32
        c.m.wr(a, 4, (c.m.rd(a, 4) * 3 + c.m.rd(b, 4)) & M32); c.m.wr(a + 4, 4, c.m.rd(a + 4, 4) ^ c.m.rd(b + 4, 4))
        c.r[0], c.r[9], c.r[10], c.r[11] = 0x2345, 0x6789, 0x0BCD, 0x2468; c.f[0], c.f[2], c.f[12], c.f[13] = 1.5, 2.5, 3.5, 4.5
    def reload(c):
        r3, r4, r5 = c.r[3] & M32, c.r[4] & M32, c.r[5] & M32
        c.m.wr(r4 + 0x124, 4, 0x3F000000 ^ (r3 & 0xFFFF)); c.m.wr(r4 + 0x128, 4, r5 ^ 0xC0DE)
        c.r[3], c.r[0], c.r[9], c.r[10] = 0x4242, 0x3456, 0x789A, 0x0CDE; c.f[0], c.f[11], c.f[12], c.f[13] = 5.5, 6.5, 11.5, 12.5
    return {0xBB8C80: rot, 0xBB85C4: mul, 0x2D4FF8: reload, 0x2F9750: lambda c: None}   # (the original call: the lifted statement after the hook makes it)


def compare_rotation(name, cpu, res):
    """registers (all 32), f0..f31 (NaN = NaN), CR and every byte the cave wrote (the handler's logged writes)"""
    for i in range(32):
        check(name + " r%d" % i, res["R"][i] == cpu.r[i] & M64, "%x != %x" % (res["R"][i], cpu.r[i] & M64))
    for i in range(32):
        check(name + " f%d" % i, same_f(res["F"][i], cpu.f[i]), "%r != %r" % (res["F"][i], cpu.f[i]))
    check(name + " cr", res["CR"] == cr_of(cpu), "%08x != %08x" % (res["CR"], cr_of(cpu)))
    got = Harness.final_mem(res)
    want = {a: cpu.m.b[a] for a in cpu.m.touched}
    check(name + " bytes written", sorted(got) == sorted(want), "handler %d bytes, cave %d bytes" % (len(got), len(want)))
    bad = [a for a, v in want.items() if got.get(a) != v]
    if bad:      # a NaN result may differ in its payload bits: the 4-byte words that are NaN on both sides count as equal
        words = {a & ~3 for a in bad}
        ok = all(is_nan_word(cpu.m.rd(w, 4)) and is_nan_word(int.from_bytes(bytes(got.get(w + i, 0) for i in range(4)), "big")) for w in words)
        check(name + " values", ok, "%d bytes differ, first at %x" % (len(bad), bad[0]))


def test_chase():
    caves = load_caves("Camera Rotation in Chase View")
    assert len(caves) == 1 and caves[0]["site"] == 0x2F9C20 and len(caves[0]["words"]) == 24, [len(c["words"]) for c in caves]
    words = caves[0]["words"]
    rnd = random.Random(5)
    STK, CAM, STAT = 0x00F00000, 0x00A00000, 0x00A10000
    angles = [0.0, 1.5707964, -1.5707964, 1.5705, -1.5705, bits_f(fbits_(1.5705) - 1), bits_f(fbits_(1.5705) + 1), 0.3, -0.3, 1.0, -2.9, 0.0001, 3.0]
    angles += [rnd.uniform(-3.2, 3.2) for _ in range(20)]
    n = 0
    for milli in (-2000, 2000, -1500, -1000):
        for ang in angles:
            a32 = f32r(ang)
            regs = {1: STK, 3: rnd.getrandbits(64), 26: CAM, 27: rnd.getrandbits(32), 29: STAT, 4: rnd.getrandbits(32), 5: rnd.getrandbits(32),
                    6: rnd.getrandbits(32), 0: rnd.getrandbits(32), 9: rnd.getrandbits(32), 10: rnd.getrandbits(64), 11: rnd.getrandbits(32), 28: rnd.getrandbits(32)}
            mem = {CAM + 0x100: fbits_(a32), STAT + 0x1C8: rnd.getrandbits(32) | 1, STK + 0x100: 0x1234}
            for i in range(12): mem[CAM + 0x40 + 4 * i] = rnd.getrandbits(32)
            mem[0x015508A0] = fbits_(f32r(milli / 1000.0)); mem[0x015508A4] = fbits_(1.5705)
            cpu = Cpu(Mem()); h = Harness(); setup_both(h, cpu, regs, mem)
            crv = rnd.getrandbits(32)
            for f in range(8): cpu.cr[f] = (crv >> ((7 - f) * 4)) & 15
            for i in range(32): cpu.f[i] = float(i) + 0.25; h.fpr(i, float(i) + 0.25)
            h.cr(crv)
            run_cave(cpu, words, rot_stubs())
            h.sw(4, 1); h.sw(5, milli); h.log(); h.site(0x2F9C1C); res = h.run()
            compare_rotation("chase m=%d a=%r" % (milli, ang), cpu, res)
            check("chase side view off", cpu.m.rd(STAT + 0x1C8, 4) == 0)
            n += 1
    print("chase: %d cases" % n)
    # off: nothing changes; a pointer that is not mapped: nothing changes (the cave would fault, the handler leaves it to the stock call)
    h = Harness(); h.reset(); h.reg(1, STK); h.reg(26, CAM); h.reg(29, STAT); h.reg(3, 5); h.log(); h.site(0x2F9C1C); res = h.run()
    check("chase off", res["R"][1] == STK and res["R"][3] == 5 and not res["W"])
    h = Harness(); h.reset(); h.reg(1, STK); h.reg(26, 0x04000000); h.reg(29, STAT); h.reg(3, 5); h.sw(4, 1); h.sw(5, -2000); h.log(); h.site(0x2F9C1C); res = h.run()
    check("chase unmapped r26", res["R"][1] == STK and res["R"][3] == 5 and not res["W"])
    # 0x2FBD58: mr r4,r26 -> mr r4,r27
    h = Harness(); h.reset(); h.reg(26, 0x1111); h.reg(27, 0x2222); h.reg(4, 0x1111); h.site(0x2FBD58); res = h.run()
    check("chase attach off", res["R"][4] == 0x1111)
    h = Harness(); h.reset(); h.reg(26, 0x1111); h.reg(27, 0x2222333344445555); h.reg(4, 0x1111); h.sw(4, 1); h.site(0x2FBD58); res = h.run()
    check("chase attach on", res["R"][4] == 0x2222333344445555)


def test_roof():
    caves = load_caves("Camera Rotation in Roof/Hood View")
    assert len(caves) == 1 and caves[0]["site"] == 0x2F6860 and len(caves[0]["words"]) == 26, [len(c["words"]) for c in caves]
    words = caves[0]["words"]
    rnd = random.Random(6)
    STK, CAM, OBJ, STAT = 0x00F00000, 0x00A00000, 0x00A20000, 0x00A10000
    nanw, infw = 0x7FC00000, 0x7F800000
    angles = [0.0, 0.3, -0.3, 1.5704, -1.5704, 1.5705, -1.5705, 1.5707964, -1.5707964, 0.9, -1.2]
    angles += [rnd.uniform(-1.6, 1.6) for _ in range(8)]
    cases = 0
    for milli in (-1000, -2000, 2000, -1500):
        for ctype in (5, 6, 4, 7, 0, 1, 0xFFFFFFFB, 8):
            for ang in angles:
                for cr7 in (1, 8, 2, 4):       # cr7 = unordered / lt / eq / gt as the stock compare left it
                    so = rnd.getrandbits(1)
                    regs = {1: STK, 3: OBJ, 4: CAM, 5: STAT, 27: CAM, 30: OBJ, 31: STAT, 29: STAT, 0: rnd.getrandbits(32), 9: rnd.getrandbits(32),
                            10: rnd.getrandbits(32), 28: STAT}
                    a32 = f32r(ang)
                    mem = {CAM + 0x1C0: ctype, CAM + 0x1C4: 0x77, CAM + 0x1C8: rnd.getrandbits(32) | 1, OBJ + 0xC: 0x00B00000 + rnd.getrandbits(8),
                           STAT + 0x100: fbits_(a32), 0x015508C0: fbits_(f32r(milli / 1000.0)), 0x015508C4: fbits_(1.5705),
                           STAT + 0x124: rnd.choice([fbits_(f32r(rnd.uniform(-2, 2))), fbits_(0.0), nanw, infw, fbits_(f32r(rnd.uniform(-9, 9)))])}
                    cpu = Cpu(Mem()); h = Harness(); setup_both(h, cpu, regs, mem)
                    cpu.r[29] = rnd.getrandbits(64)                   # the interpreter runs the cave's own first word, clrldi r29,r5,32
                    crv = (rnd.getrandbits(32) & ~0xFF) | (rnd.getrandbits(4) << 4) | cr7
                    for f in range(8): cpu.cr[f] = (crv >> ((7 - f) * 4)) & 15
                    cpu.so = so
                    for i in range(32): cpu.f[i] = float(i) + 0.25; h.fpr(i, float(i) + 0.25)
                    cpu.f[13] = a32; h.fpr(13, a32)      # f13 = the look angle (the stock code loaded it from [r5+0x100])
                    h.cr(crv); h.xer(so << 31)
                    run_cave(cpu, words, rot_stubs())
                    h.sw(6, 1); h.sw(7, milli); h.log(); h.site(0x2F6860); res = h.run()
                    compare_rotation("roof t=%x m=%d a=%r cr7=%d" % (ctype, milli, ang, cr7), cpu, res)
                    cases += 1
    print("roof: %d cases" % cases)
    h = Harness(); h.reset(); h.reg(27, CAM); h.reg(31, STAT); h.reg(30, OBJ); h.reg(9, 0x99); h.log(); h.site(0x2F6860); res = h.run()   # off
    check("roof off", res["R"][9] == 0x99 and not res["W"])


for t in (test_glare, test_smoke, test_wheel, test_aspect, test_chase, test_roof):
    print("--", t.__name__)
    t()
print("FAILED: %d" % len(fails) if fails else "all patch cave tests passed")
sys.exit(1 if fails else 0)
