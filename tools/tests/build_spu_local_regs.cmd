@echo off
rem Builds the SPU local-regs equivalence fuzzer: tools\tests\test_spu_local_regs.c + the 24 lifted sources
rem (6 job modules x {plain, merged} x {ref, opt}) prepared by tools\tests\prepare_spu_local_regs.py.
rem   usage: build_spu_local_regs.cmd [nodiag|diag] [bringup] [all] [run]
rem     nodiag (default) = -DSPU_NO_LS_DIAG=1, diag = -DSPU_NO_LS_DIAG=0 (the real build's two variants)
rem     bringup          = the opt sources are lifted WITHOUT --local-regs (ref and opt are the same code; 0 mismatches expected)
rem     all              = every job module of the engine ELF, plain shape only (2 sources a module), in c_fuzz_all instead of c_fuzz
rem     run              = after the build run the fuzzer with the standard arguments: --iters-a %FZ_ITERS_A% (default 512: iterations per float
rem                        mode of every Track A function), plus --iters 32 for "all"; FZ_RUN_ARGS adds more; the exit code is the fuzzer's
rem   output: <port>\scratch\p6c_repro\c_fuzz[_all]\test_spu_local_regs_<nodiag|diag>.exe, objects in its obj_<nodiag|diag>
rem   environment (all optional):
rem     SPU_FZ_PYTHON   python for the lifts (default: python on PATH)
rem     FZ_VCVARS       vcvars64.bat (default: Visual Studio 2022 Community under %ProgramFiles%)
rem     FZ_CC           clang-cl.exe (default: the LLVM that ships with that Visual Studio, else clang-cl on PATH)
rem     FZ_ITERS_A      --iters-a of the "run" argument (default 512)
rem     FZ_RUN_ARGS     extra arguments of the "run" argument
rem     FZ_SKIP_PREPARE=1  reuse the lifts already in c_fuzz (they must have been made in the same mode: bringup or not)
if /i "%~1"==":cc" goto cc_worker
setlocal
for %%I in ("%~dp0..\..") do set "NC_ROOT=%%~fI"
set "FZ_DIAG=nodiag"
set "FZ_BRING="
set "FZ_ALL="
set "FZ_RUN="
:args
if "%~1"=="" goto argsdone
if /i "%~1"=="nodiag" set "FZ_DIAG=nodiag"
if /i "%~1"=="diag" set "FZ_DIAG=diag"
if /i "%~1"=="bringup" set "FZ_BRING=1"
if /i "%~1"=="all" set "FZ_ALL=1"
if /i "%~1"=="run" set "FZ_RUN=1"
shift
goto args
:argsdone
set "WORK=%NC_ROOT%\scratch\p6c_repro\c_fuzz"
if defined FZ_ALL set "WORK=%NC_ROOT%\scratch\p6c_repro\c_fuzz_all"
set "OBJDIR=%WORK%\obj_%FZ_DIAG%"
set "EXE=%WORK%\test_spu_local_regs_%FZ_DIAG%.exe"
set "FZ_VC=%FZ_VCVARS%"
if "%FZ_VC%"=="" set "FZ_VC=%ProgramFiles%\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
call "%FZ_VC%" >nul
if errorlevel 1 echo build_spu_local_regs: vcvars64.bat not found or failed [%FZ_VC%]; set FZ_VCVARS & exit /b 1
set "FZ_CCX=%FZ_CC%"
if not "%FZ_CCX%"=="" goto cc_found
set "FZ_CCX=%ProgramFiles%\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin\clang-cl.exe"
if exist "%FZ_CCX%" goto cc_found
for /f "delims=" %%I in ('where clang-cl 2^>nul') do if not defined FZ_CCW set "FZ_CCW=%%I"
set "FZ_CCX=%FZ_CCW%"
:cc_found
if not exist "%FZ_CCX%" echo build_spu_local_regs: clang-cl not found; set FZ_CC & exit /b 1
set "FZ_CC=%FZ_CCX%"
set "FZ_PY=%SPU_FZ_PYTHON%"
if "%FZ_PY%"=="" set "FZ_PY=python"

call :now T0
if "%FZ_SKIP_PREPARE%"=="1" goto prepared
set "FZ_PREP="
if defined FZ_BRING set "FZ_PREP=--no-local-regs"
if defined FZ_ALL set "FZ_PREP=%FZ_PREP% --all-modules"
echo build_spu_local_regs: lifting the module sources into %WORK% %FZ_PREP%
"%FZ_PY%" -X utf8 "%NC_ROOT%\tools\tests\prepare_spu_local_regs.py" "%WORK%" %FZ_PREP%
if errorlevel 1 echo build_spu_local_regs: prepare failed & exit /b 1
:prepared
call :now T1

set "FZ_DEFS=-DSPU_ASSUME_RZ=1 -DSPU_CALL_FAST_PATH -DSPU_CTX_TRAMPOLINE=1 -DSPU_USE_DISPATCH_MT -DSPU_WRCH_INLINE=1 /DWIN32 /D_WINDOWS /D_CRT_SECURE_NO_WARNINGS"
if "%FZ_DIAG%"=="diag" (set "FZ_DEFS=%FZ_DEFS% -DSPU_NO_LS_DIAG=0") else (set "FZ_DEFS=%FZ_DEFS% -DSPU_NO_LS_DIAG=1")
set "FZ_OPT=/O2 /Ob2 /DNDEBUG /std:c17 -MD -fno-strict-aliasing -fwrapv -mavx2 -mfma -mbmi -mbmi2 -mlzcnt -mmovbe -mpopcnt -mf16c /clang:-ffp-contract=off -O2 -msse4.1 /GS- -w -Wno-unknown-argument"
set "FZ_INC=-I"%NC_ROOT%\ps3recomp\runtime\spu" -I"%NC_ROOT%\recompiled" -I"%NC_ROOT%\ps3recomp\include" -I"%NC_ROOT%\ps3recomp\runtime\ppu" -I"%NC_ROOT%\ps3recomp\runtime\memory" -I"%NC_ROOT%\ps3recomp\runtime\syscalls" -I"%NC_ROOT%\ps3recomp\runtime\platform" -I"%NC_ROOT%\ps3recomp\libs\video" -I"%NC_ROOT%""
set "FZ_CFLAGS=/nologo /TC %FZ_DEFS% %FZ_OPT% %FZ_INC% "-Dgoto=if (fz_tick()) return; else goto" /FI"%WORK%\fz_pre.h""

if exist "%OBJDIR%" rmdir /s /q "%OBJDIR%"
mkdir "%OBJDIR%"
set NSRC=0
for /d %%D in ("%WORK%\ref_*" "%WORK%\opt_*") do call :spawn "%%~nxD"
echo build_spu_local_regs: compiling %NSRC% lifted sources in parallel (%FZ_DIAG%)
:waitloop
set CNT=0
for %%F in ("%OBJDIR%\*.rc") do set /a CNT+=1
if %CNT% GEQ %NSRC% goto waitdone
ping -n 3 127.0.0.1 >nul
goto waitloop
:waitdone
findstr /v /r /x "0" "%OBJDIR%\*.rc" >nul
if not errorlevel 1 goto compile_failed
call :now T2

set "FZ_HFLAGS=/nologo /TC %FZ_DEFS% %FZ_OPT% %FZ_INC% -I"%WORK%""
echo build_spu_local_regs: compiling the harness and linking
"%FZ_CC%" %FZ_HFLAGS% /c "%NC_ROOT%\tools\tests\test_spu_local_regs.c" /Fo"%OBJDIR%\harness.obj"
if errorlevel 1 echo build_spu_local_regs: harness compile failed & exit /b 1
rem the objects go to the linker through a response file (112 paths do not fit a command line)
if exist "%OBJDIR%\objs.rsp" del "%OBJDIR%\objs.rsp"
for %%F in ("%OBJDIR%\*.obj") do >>"%OBJDIR%\objs.rsp" echo "%%~fF"
rem NOICF: identical-code folding would give two lifted functions one address, and the trampoline-target mapping of the harness needs them apart
"%FZ_CC%" /nologo -MD @"%OBJDIR%\objs.rsp" /Fe"%EXE%" /link /STACK:8388608 /OPT:REF /OPT:NOICF
if errorlevel 1 echo build_spu_local_regs: link failed & exit /b 1
call :now T3
set /a TP=T1-T0
set /a TC=T2-T1
set /a TL=T3-T2
echo build_spu_local_regs: ok %EXE%
echo build_spu_local_regs: wall time prepare/lift %TP% s, compile of the lifted sources %TC% s, harness+link %TL% s, total %TP%+%TC%+%TL% s
if defined FZ_RUN goto runit
exit /b 0

:runit
if "%FZ_ITERS_A%"=="" set "FZ_ITERS_A=512"
set "FZ_RARGS=--iters-a %FZ_ITERS_A% %FZ_RUN_ARGS%"
if defined FZ_ALL set "FZ_RARGS=--iters 32 %FZ_RARGS%"
echo build_spu_local_regs: running "%EXE%" %FZ_RARGS%
"%EXE%" %FZ_RARGS%
exit /b %errorlevel%

:compile_failed
echo build_spu_local_regs: compile of a lifted source FAILED
for %%F in ("%OBJDIR%\*.log") do if %%~zF GTR 0 type "%%F"
exit /b 1

:spawn
set /a NSRC+=1
start "" /b cmd /c ""%~f0" :cc "%WORK%\%~1\spu_recomp.c" "%OBJDIR%\%~1.obj""
exit /b 0

:cc_worker
"%FZ_CC%" %FZ_CFLAGS% /c "%~2" /Fo"%~3" >"%~3.log" 2>&1
>"%~3.rc" echo %errorlevel%
exit /b 0

:now
rem %1 = variable that receives the seconds since midnight
set "TT=%TIME: =0%"
set /a "%~1=(1%TT:~0,2%-100)*3600+(1%TT:~3,2%-100)*60+(1%TT:~6,2%-100)"
exit /b 0
