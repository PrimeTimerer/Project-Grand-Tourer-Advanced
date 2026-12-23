@echo off
setlocal
if "%~1"=="" exit /b 2
set "S1_ROOT=%~dp0..\.."
set "S1_OUT=%~f1"
set "TMP=%S1_OUT%"
set "TEMP=%S1_OUT%"
set "PYTHONDONTWRITEBYTECODE=1"
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "S1_CC=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin\clang-cl.exe"
set S1_FLAGS=/nologo /TC /std:c11 /O2 /W4 /WX /Gy /D_CRT_SECURE_NO_WARNINGS /clang:-fno-strict-aliasing /clang:-fwrapv /clang:-msse4.1 /clang:-mavx2 /clang:-mfma /clang:-ffp-contract=off
rem Runtime headers leave ctx unused in spu_ls_read128_ls when LS diagnostics are disabled.
set S1_PROD=/DSPU_USE_DISPATCH_MT /DSPU_CALL_FAST_PATH /DSPU_ASSUME_RZ=1 /DSPU_NO_LS_DIAG=1 /DSPU_CTX_TRAMPOLINE=1 /DSPU_WRCH_INLINE=1 /GS- /clang:-Wno-unused-parameter
set S1_INC=/I "%S1_ROOT%\ps3recomp\runtime\spu" /I "%S1_ROOT%\ps3recomp\runtime\platform" /I "%S1_ROOT%\ps3recomp\include" /I "%S1_OUT%"
py -3.12 "%S1_ROOT%\tools\optimize_spu_0184.py" --check --fixture "%S1_OUT%\spu_img240_0184.inc" || exit /b 1
pushd "%S1_OUT%" || exit /b 1
"%S1_CC%" %S1_FLAGS% %S1_INC% %S1_PROD% "%~dp0test_spu_img240_0184.c" /Fetest_spu_img240_0184.exe /Fotest_spu_img240_0184.obj /link /OPT:REF || exit /b 1
"%S1_CC%" %S1_FLAGS% %S1_INC% "%~dp0test_spu_img240_0184.c" /Fetest_spu_img240_0184_diag.exe /Fotest_spu_img240_0184_diag.obj /link /OPT:REF || exit /b 1
"%S1_CC%" %S1_FLAGS% %S1_INC% %S1_PROD% /c "%S1_ROOT%\spu_jobs\jobmod_368fe4d00366_e0030\spu_recomp.c" /Fospu_img240_0184_module.obj
set "S1_RC=%ERRORLEVEL%"
popd
exit /b %S1_RC%
