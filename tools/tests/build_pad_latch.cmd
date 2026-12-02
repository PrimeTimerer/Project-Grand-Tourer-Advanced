@echo off
rem Builds and runs tools\tests\test_pad_latch.c against ps3recomp\libs\input\pad_latch.h (the code cellPad.c uses).
rem usage: build_pad_latch.cmd <dir>      (the exe is written to <dir>)
if "%~1"=="" exit /b 2
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "NC_ROOT=%~dp0..\.."
set "NC_OUT=%~1"
if not exist "%NC_OUT%" mkdir "%NC_OUT%"
set "NC_INC=%NC_ROOT%\ps3recomp\libs\input"
if exist "%NC_ROOT%\scratch\pad27\ps3recomp\libs\input\pad_latch.h" if not exist "%NC_INC%\pad_latch.h" set "NC_INC=%NC_ROOT%\scratch\pad27\ps3recomp\libs\input"
set "NC_CC=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin\clang-cl.exe"
"%NC_CC%" /std:c17 /O2 -Wall -Wextra "-I%NC_INC%" "%NC_ROOT%\tools\tests\test_pad_latch.c" "/Fe:%NC_OUT%\test_pad_latch.exe" "/Fo:%NC_OUT%\test_pad_latch.obj" || exit /b 1
"%NC_OUT%\test_pad_latch.exe"
