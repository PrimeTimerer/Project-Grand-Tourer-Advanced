@echo off
rem Usage: build_native_cull_0185.cmd OUT PRE0185_CULL PRE0185_IMG249
if "%~3"=="" exit /b 2
set "NC_ROOT=%~dp0..\.."
set "NC_OUT=%~f1"
set "TMP=%NC_OUT%"
set "TEMP=%NC_OUT%"
set PYTHONDONTWRITEBYTECODE=1
set "NC_OLD_CULL=%~f2"
set "NC_OLD_IMG=%~f3"
cd /d "%NC_OUT%" || exit /b 1
python "%NC_ROOT%\tools\tests\prepare_native_cull_0185.py" "%NC_OLD_IMG%" "%NC_OUT%" || exit /b 1
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "NC_CC=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin\clang-cl.exe"
set NC_COMMON=/nologo /TC /std:c11 /O2 /W4 /WX /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /DSPU_DIRECT_TAILCALLS -fno-strict-aliasing /clang:-fwrapv -msse4.1 -mavx2 -mfma /I "%NC_ROOT%\ps3recomp\runtime\spu" /I "%NC_ROOT%\ps3recomp\include" /I "%NC_ROOT%\ps3recomp\runtime\platform" /I "%NC_ROOT%\ps3recomp\runtime" /I "%NC_OUT%"
"%NC_CC%" %NC_COMMON% /c "%NC_ROOT%\tools\tests\pdi_leaf_callbacks.c" /Focallbacks.obj || exit /b 1
"%NC_CC%" %NC_COMMON% /c "%NC_ROOT%\src\gt6_native_cull.c" /Fonative_cull.obj || exit /b 1
"%NC_CC%" %NC_COMMON% /Dgt6_native_cull_13d20=gt6_native_cull_0184 /c "%NC_OLD_CULL%" /Focull0184.obj || exit /b 1
"%NC_CC%" %NC_COMMON% "%NC_ROOT%\tools\tests\test_native_cull_0185.c" /Fetest_native_cull_0185.exe /Fotest_native_cull.obj /link /OPT:REF callbacks.obj native_cull.obj cull0184.obj || exit /b 1
