@echo off
rem [GT6 0213] builds the harness of test_patch_caves.py: gt6_patch_caves.cpp + a flat guest memory. Output: %TEMP%\patch_caves_test.exe (or the path given)
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
set ROOT=%~dp0..\..
set OUT=%~1
if "%OUT%"=="" set OUT=%TEMP%\patch_caves_test.exe
set I=-I%ROOT%\recompiled -I%ROOT%\ps3recomp\include -I%ROOT%\ps3recomp\runtime\ppu -I%ROOT%\ps3recomp\runtime\spu -I%ROOT%\ps3recomp\runtime\memory -I%ROOT%\ps3recomp\runtime\syscalls -I%ROOT%\ps3recomp\runtime\platform -I%ROOT% -I%ROOT%\src
"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin\clang-cl.exe" /nologo /O1 /EHsc -std:c++20 -w -mavx2 -mfma /clang:-ffp-contract=off %I% /Fo%TEMP%\ /Fe%OUT% %ROOT%\src\gt6_patch_caves.cpp %~dp0patch_caves_vm.cpp %~dp0patch_caves_main.cpp user32.lib
