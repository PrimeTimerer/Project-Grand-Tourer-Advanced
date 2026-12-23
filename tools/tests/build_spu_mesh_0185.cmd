@echo off
setlocal
if "%~1"=="" exit /b 2
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "ROOT=%~dp0..\.."
set "OUT=%~f1"
set "TEMP=%OUT%"
set "TMP=%OUT%"
cd /d "%OUT%" || exit /b 1
set "CC=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin\clang-cl.exe"
set FLAGS=/nologo /TC /std:c11 /O2 /Ob2 /W4 /WX /D_CRT_SECURE_NO_WARNINGS -fno-strict-aliasing /clang:-fwrapv -msse4.1 -mavx2 -mfma /I "%ROOT%\ps3recomp\runtime\spu" /I "%ROOT%\ps3recomp\include" /I "%ROOT%\ps3recomp\runtime\platform" /I "%ROOT%\ps3recomp\runtime" /I "%OUT%"
"%CC%" %FLAGS% /c "%ROOT%\tools\tests\pdi_leaf_callbacks.c" /Fomesh_callbacks.obj || exit /b 1
"%CC%" %FLAGS% "%ROOT%\tools\tests\test_spu_mesh_0185.c" /Fetest_spu_mesh_0185.exe /Fotest_spu_mesh_0185.obj /link /OPT:REF mesh_callbacks.obj || exit /b 1
