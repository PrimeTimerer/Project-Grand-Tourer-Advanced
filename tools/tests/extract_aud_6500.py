# extract_aud_6500.py - cuts the socisynth leaf 0x6500 (and, for the chain test, 0x6A80) (GT6_AUDIO_AVX512_BEGIN/END blocks of
# spu_audio/gt6_socisynth_04c00/spu_recomp.c) into tools/tests/gen/aud_ref_6500x.c and gen/aud_ref_6a80x.c for test_aud_6500.c.
# The leaf under test keeps the plain names aud_ref_*; the 0x6A80 file (the exit target, linked only in the chain test) is renamed
# aud_ref6a80_*. The exit targets 0x6A80 / 0x6BE0 are supplied by the test (recorders, or in the chain test the lifted 0x6A80).
import os, subprocess, sys
here = os.path.dirname(os.path.abspath(__file__))
leaf = os.path.join(here, "extract_aud_leaf.py")
a = os.path.join(here, "gen", "aud_ref_6500x.c")
b = os.path.join(here, "gen", "aud_ref_6a80x.c")
for fn, out in (("00006500", a), ("00006A80", b)):
    r = subprocess.call([sys.executable, "-I", leaf, "spu_audio/gt6_socisynth_04c00", fn, out])
    if r:
        sys.exit(r)
t = open(b, encoding="utf-8").read()
t = t.replace("aud_ref_avx2", "aud_ref6a80_avx2").replace("aud_ref_avx512", "aud_ref6a80_avx512").replace("aud_ref_dispatch", "aud_ref6a80_dispatch")
with open(b, "w", encoding="utf-8", newline="\n") as f:
    f.write(t)
