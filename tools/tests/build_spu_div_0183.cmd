@echo off
setlocal
if "%~1"=="" exit /b 2
set "S2_ROOT=%~dp0..\.."
set "S2_OUT=%~f1"
set "TMP=%S2_OUT%"
set "TEMP=%S2_OUT%"
set "PYTHONDONTWRITEBYTECODE=1"
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "S2_CC=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin\clang-cl.exe"
set S2_FLAGS=/nologo /TC /std:c11 /O2 /W4 /WX /Gy /D_CRT_SECURE_NO_WARNINGS /clang:-fno-strict-aliasing /clang:-fwrapv /clang:-msse4.1 /clang:-mavx2 /clang:-mfma
rem Runtime headers leave ctx unused in spu_ls_read128_ls when LS diagnostics are disabled.
set S2_PROD=/DSPU_USE_DISPATCH_MT /DSPU_CALL_FAST_PATH /DSPU_ASSUME_RZ=1 /DSPU_NO_LS_DIAG=1 /DSPU_CTX_TRAMPOLINE=1 /DSPU_WRCH_INLINE=1 /GS- /clang:-Wno-unused-parameter
set S2_INC=/I "%S2_ROOT%\ps3recomp\runtime\spu" /I "%S2_ROOT%\ps3recomp\runtime\platform" /I "%S2_ROOT%\ps3recomp\include" /I "%S2_OUT%"
py -3.12 "%S2_ROOT%\tools\optimize_spu_div_0183.py" --check || exit /b 1
py -3.12 "%~dp0prepare_spu_div_0183.py" "%S2_OUT%\spu_div_0183.inc" || exit /b 1
pushd "%S2_OUT%" || exit /b 1
"%S2_CC%" %S2_FLAGS% %S2_INC% %S2_PROD% "%~dp0test_spu_div_0183.c" /Fetest_spu_div_0183.exe /Fotest_spu_div_0183.obj /link /OPT:REF || exit /b 1
"%S2_CC%" %S2_FLAGS% %S2_INC% "%~dp0test_spu_div_0183.c" /Fetest_spu_div_0183_diag.exe /Fotest_spu_div_0183_diag.obj /link /OPT:REF || exit /b 1
"%S2_CC%" %S2_FLAGS% %S2_INC% %S2_PROD% /c "%S2_ROOT%\spu_jobs\jobmod_11432aeea989_e0030\spu_recomp.c" /Fospu_div_0183_module.obj
set "S2_RC=%ERRORLEVEL%"
popd
exit /b %S2_RC%
