@echo off
rem Builds tools\tests\test_eb57.c (offline harness for the graphics curve loop 0x4958 of job module eb57) with the flags of the lifted job sources.
rem usage: build_eb57.cmd <dir>      (runs extract_eb57.py first so the reference is always the current lifter output)
if "%~1"=="" exit /b 2
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "NC_ROOT=%~dp0..\.."
set "NC_OUT=%~1"
if not exist "%NC_OUT%" mkdir "%NC_OUT%"
python -I "%NC_ROOT%\tools\tests\extract_eb57.py" %2 || exit /b 1
set "NC_CC=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin\clang-cl.exe"
set NC_COMMON=/nologo /TC /std:c17 /O2 /Ob2 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS -DSPU_CALL_FAST_PATH -DSPU_USE_DISPATCH_MT -DSPU_WRCH_INLINE=1 -w -fno-strict-aliasing -fwrapv -msse4.1 -mavx2 -mfma -mbmi -mbmi2 -mlzcnt -mmovbe -mpopcnt -mf16c /clang:-ffp-contract=off /I "%NC_ROOT%\ps3recomp\runtime\spu" /I "%NC_ROOT%\ps3recomp\include" /I "%NC_ROOT%\ps3recomp\runtime\platform" /I "%NC_ROOT%\ps3recomp\runtime"
"%NC_CC%" %NC_COMMON% /c "%NC_ROOT%\tools\tests\pdi_leaf_callbacks.c" /Fo"%NC_OUT%\callbacks.obj" || exit /b 1
"%NC_CC%" %NC_COMMON% "%NC_ROOT%\tools\tests\test_eb57.c" "%NC_ROOT%\tools\tests\gen\eb57_ref.c" "%NC_ROOT%\tools\tests\eb57_new.c" /Fe"%NC_OUT%\test_eb57.exe" /Fo"%NC_OUT%\\" /link /OPT:REF "%NC_OUT%\callbacks.obj" || exit /b 1
