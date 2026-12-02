# extract_aud_dist19598.py - cuts the socepdidist leaf 0x19598 (GT6_AUDIO_AVX512_BEGIN/END block of
# spu_audio/gt6_socepdidist_18c00/spu_recomp.c) into tools/tests/gen/aud_ref_dist19598.c for test_aud_dist19598.c.
# Exit target 0x195CC is supplied by the test (a recorder).
import os, subprocess, sys
here = os.path.dirname(os.path.abspath(__file__))
r = subprocess.call([sys.executable, "-I", os.path.join(here, "extract_aud_leaf.py"), "spu_audio/gt6_socepdidist_18c00", "00019598",
                     os.path.join(here, "gen", "aud_ref_dist19598.c")])
sys.exit(r)
