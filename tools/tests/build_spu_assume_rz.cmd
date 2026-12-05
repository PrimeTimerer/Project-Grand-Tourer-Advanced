@echo off
rem Builds tools\tests\test_spu_assume_rz.c with the flags of the lifted SPU sources.
rem   usage: build_spu_assume_rz.cmd <outdir> [noassume] [extra clang-cl flags]
rem   default: -DSPU_ASSUME_RZ=1; with "noassume" as the second argument it builds without that macro (headers without it).
rem   env SPU_RT_DIR = the directory that holds spu_helpers.h / spu_context.h (default: ps3recomp\runtime\spu of this tree).
if "%~1"=="" exit /b 2
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "NC_ROOT=%~dp0..\.."
set "NC_OUT=%~1"
if not exist "%NC_OUT%" mkdir "%NC_OUT%"
set "NC_RT=%SPU_RT_DIR%"
if "%NC_RT%"=="" set "NC_RT=%NC_ROOT%\ps3recomp\runtime\spu"
set "NC_ASSUME=-DSPU_ASSUME_RZ=1"
set "NC_EXTRA="
shift
if /i "%~1"=="noassume" (set "NC_ASSUME=" & shift)
:args
if "%~1"=="" goto argsdone
set NC_EXTRA=%NC_EXTRA% %1
shift
goto args
:argsdone
set "NC_CC=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin\clang-cl.exe"
set NC_COMMON=/nologo /TC /std:c17 /O2 /Ob2 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS -w -fno-strict-aliasing -fwrapv -msse4.1 -mavx2 -mfma /clang:-ffp-contract=off %NC_ASSUME% %NC_EXTRA% /I "%NC_RT%" /I "%NC_ROOT%\ps3recomp\include" /I "%NC_ROOT%\ps3recomp\runtime\platform" /I "%NC_ROOT%\ps3recomp\runtime"
echo build_spu_assume_rz: headers from %NC_RT%, macro [%NC_ASSUME%], extra [%NC_EXTRA%]
"%NC_CC%" %NC_COMMON% /c "%NC_ROOT%\tools\tests\pdi_leaf_callbacks.c" /Fo"%NC_OUT%\callbacks.obj" || exit /b 1
"%NC_CC%" %NC_COMMON% "%NC_ROOT%\tools\tests\test_spu_assume_rz.c" /Fe"%NC_OUT%\test_spu_assume_rz.exe" /Fo"%NC_OUT%\test_spu_assume_rz.obj" /link /OPT:REF "%NC_OUT%\callbacks.obj" || exit /b 1
