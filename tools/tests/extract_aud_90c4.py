# extract_aud_90c4.py - cuts the socisynth resampler leaf 0x90C4 (GT6_AUDIO_AVX512_BEGIN/END block of
# spu_audio/gt6_socisynth_04c00/spu_recomp.c) into tools/tests/gen/aud_ref_90C4.c for test_aud_90c4.c (aud_ref_avx2 / _avx512 / _dispatch).
# The exit targets 0xA058 / 0x9180 are supplied by the test (recorders).
import os, subprocess, sys
here = os.path.dirname(os.path.abspath(__file__))
leaf = os.path.join(here, "extract_aud_leaf.py")
r = subprocess.call([sys.executable, "-I", leaf, "spu_audio/gt6_socisynth_04c00", "000090C4", os.path.join(here, "gen", "aud_ref_90C4.c")])
sys.exit(r)
