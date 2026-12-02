@echo off
rem Builds tools\tests\test_aud_6500.c (offline harness for the socisynth voice decode 0x6500) with the flags of the lifted audio sources.
rem usage: build_aud_6500.cmd <dir>      (runs extract_aud_6500.py first so the reference is always the current lifter output)
rem Two programs: test_aud_6500.exe (leaf test: both exits are recorders) and test_aud_6500_chain.exe (the lifted 0x6A80 / 0x6500 loop runs after the leaf, to the exit 0x6BE0).
if "%~1"=="" exit /b 2
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "NC_ROOT=%~dp0..\.."
set "NC_OUT=%~1"
if not exist "%NC_OUT%" mkdir "%NC_OUT%"
python -I "%NC_ROOT%\tools\tests\extract_aud_6500.py" || exit /b 1
set "NC_CC=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin\clang-cl.exe"
set NC_COMMON=/nologo /TC /std:c17 /O2 /Ob2 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS -DSPU_CALL_FAST_PATH -DSPU_USE_DISPATCH_MT -DSPU_WRCH_INLINE=1 -w -fno-strict-aliasing -fwrapv -msse4.1 -mavx2 -mfma -mbmi -mbmi2 -mlzcnt -mmovbe -mpopcnt -mf16c /clang:-ffp-contract=off /I "%NC_ROOT%\ps3recomp\runtime\spu" /I "%NC_ROOT%\ps3recomp\include" /I "%NC_ROOT%\ps3recomp\runtime\platform" /I "%NC_ROOT%\ps3recomp\runtime" /I "%NC_ROOT%\spu_audio"
"%NC_CC%" %NC_COMMON% /c "%NC_ROOT%\tools\tests\pdi_leaf_callbacks.c" /Fo"%NC_OUT%\callbacks.obj" || exit /b 1
"%NC_CC%" %NC_COMMON% -DAUD_STATS "%NC_ROOT%\tools\tests\test_aud_6500.c" "%NC_ROOT%\tools\tests\gen\aud_ref_6500x.c" "%NC_ROOT%\tools\tests\aud_leaf_new_6500.c" "%NC_ROOT%\spu_audio\audio_isa.c" /Fe"%NC_OUT%\test_aud_6500.exe" /Fo"%NC_OUT%\\" /link /OPT:REF "%NC_OUT%\callbacks.obj" || exit /b 1
"%NC_CC%" %NC_COMMON% -DAUD_STATS -DAUD_CHAIN "%NC_ROOT%\tools\tests\test_aud_6500.c" "%NC_ROOT%\tools\tests\gen\aud_ref_6500x.c" "%NC_ROOT%\tools\tests\gen\aud_ref_6a80x.c" "%NC_ROOT%\tools\tests\aud_leaf_new_6500.c" "%NC_ROOT%\spu_audio\audio_isa.c" /Fe"%NC_OUT%\test_aud_6500_chain.exe" /Fo"%NC_OUT%\\" /link /OPT:REF "%NC_OUT%\callbacks.obj" || exit /b 1
