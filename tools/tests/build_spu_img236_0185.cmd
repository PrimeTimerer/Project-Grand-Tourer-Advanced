@echo off
setlocal
if "%~1"=="" exit /b 2
set "R3_MODULE=%~dp0..\..\spu_jobs\jobmod_44ed3fe39dae_e0030"
set "R3_ROOT=%~dp0..\.."
set "R3_OUT=%~f1"
set "TMP=%R3_OUT%"
set "TEMP=%R3_OUT%"
set "PYTHONDONTWRITEBYTECODE=1"
pushd "%R3_OUT%" || exit /b 1
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "R3_CC=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin\clang-cl.exe"
set R3_FLAGS=/nologo /TC /std:c11 /O2 /W4 /WX /Gy /D_CRT_SECURE_NO_WARNINGS /clang:-fno-strict-aliasing /clang:-fwrapv /clang:-msse4.1 /clang:-mavx2 /clang:-mfma /clang:-ffp-contract=off
set R3_PROD=/DSPU_USE_DISPATCH_MT /DSPU_CALL_FAST_PATH /DSPU_ASSUME_RZ=1 /DSPU_NO_LS_DIAG=1 /DSPU_CTX_TRAMPOLINE=1 /DSPU_WRCH_INLINE=1 /GS-
set R3_INC=/I "%R3_ROOT%\ps3recomp\runtime\spu" /I "%R3_ROOT%\ps3recomp\runtime\platform" /I "%R3_ROOT%\ps3recomp\include" /I "%R3_OUT%" /I "%R3_MODULE%"
py -3.12 "%R3_ROOT%\tools\optimize_img236_0185.py" --check --fixture "%R3_OUT%\img236_0185.inc" || exit /b 1
"%R3_CC%" %R3_FLAGS% %R3_INC% %R3_PROD% "%~dp0test_spu_img236_0185.c" /Fetest_spu_img236_0185.exe /Fotest_spu_img236_0185.obj /link /OPT:REF || exit /b 1
py -3.12 "%R3_ROOT%\tools\optimize_img236_0185.py" --source-output "%R3_OUT%\candidate_module.c" --select 00026C70 00025A00 0001CE90 00004FC8 00017DDC 00014710 || exit /b 1
"%R3_CC%" %R3_FLAGS% %R3_INC% %R3_PROD% /Zs "%R3_OUT%\candidate_module.c"
exit /b %ERRORLEVEL%
