# extract_aud_6a80.py - cuts the socisynth leaves 0x6A80 (and, for the chain test, 0x6500) (GT6_AUDIO_AVX512_BEGIN/END blocks of
# spu_audio/gt6_socisynth_04c00/spu_recomp.c) into tools/tests/gen/aud_ref_6a80.c and gen/aud_ref_6500.c for test_aud_6a80.c.
# It is extract_aud_leaf.py with this leaf's defaults; the exit targets 0x6500 / 0x6BE0 are supplied by the test (recorders,
# or in the chain test the lifted 0x6500 of aud_ref_6500.c, whose helper names are renamed aud_ref6500_*).
import os, re, subprocess, sys
here = os.path.dirname(os.path.abspath(__file__))
leaf = os.path.join(here, "extract_aud_leaf.py")
a = os.path.join(here, "gen", "aud_ref_6a80.c")
b = os.path.join(here, "gen", "aud_ref_6500.c")
for fn, out in (("00006A80", a), ("00006500", b)):
    r = subprocess.call([sys.executable, "-I", leaf, "spu_audio/gt6_socisynth_04c00", fn, out])
    if r:
        sys.exit(r)
t = open(b, encoding="utf-8").read()
t = t.replace("aud_ref_avx2", "aud_ref6500_avx2").replace("aud_ref_avx512", "aud_ref6500_avx512").replace("aud_ref_dispatch", "aud_ref6500_dispatch")
# the 0x6500 file declares its exit target 0x6A80 as an extern: that is the 6A80 reference file's wrapper
with open(b, "w", encoding="utf-8", newline="\n") as f:
    f.write(t)
