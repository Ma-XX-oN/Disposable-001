@echo off
rem Build the code under test with MSVC 2022, inlining off (/Ob0), at /O2 and
rem at /Od, each with a PDB; then the driver against frida-gum's Windows devkit.
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d C:\tmp\frida-new-test
cl /nologo /std:c++17 /EHsc /O2 /Ob0 /Zi /MD /LD cases.cpp /Fe:msvc-O2.dll /Fo:msvc-O2.obj /Fd:msvc-O2-cl.pdb /link /DEBUG /OPT:REF /OPT:NOICF /PDB:msvc-O2.pdb || exit /b 1
cl /nologo /std:c++17 /EHsc /Od /Ob0 /Zi /MD /LD cases.cpp /Fe:msvc-Od.dll /Fo:msvc-Od.obj /Fd:msvc-Od-cl.pdb /link /DEBUG /OPT:REF /OPT:NOICF /PDB:msvc-Od.pdb || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /O2 /Zi /I C:\tmp\frida-devkit\windows-x86_64 driver.cpp /Fe:driver.exe /link /LIBPATH:C:\tmp\frida-devkit\windows-x86_64 /DEBUG frida-gum.lib dbghelp.lib advapi32.lib ole32.lib shell32.lib user32.lib || exit /b 1
