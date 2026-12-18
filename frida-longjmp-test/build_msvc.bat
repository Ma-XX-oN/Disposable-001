@echo off
rem Build the code under test with MSVC 2022 at /Od with inlining off (/Ob0),
rem with and without C++ exceptions, each with a PDB; then the driver against
rem frida-gum's Windows devkit.
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d C:\tmp\frida-longjmp-test
cl /nologo /std:c++17 /EHsc /Od /Ob0 /Zi /MD /LD skeletons.cpp /Fe:msvc-Od.dll /Fo:msvc-Od.obj /Fd:msvc-Od-cl.pdb /link /DEBUG /PDB:msvc-Od.pdb || exit /b 1
cl /nologo /std:c++17 /EHs-c- /D_HAS_EXCEPTIONS=0 /Od /Ob0 /Zi /MD /LD skeletons.cpp /Fe:msvc-Od-noexc.dll /Fo:msvc-Od-noexc.obj /Fd:msvc-Od-noexc-cl.pdb /link /DEBUG /PDB:msvc-Od-noexc.pdb || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /Od /Zi /I C:\tmp\frida-devkit\windows-x86_64 driver.cpp /Fe:driver.exe /link /LIBPATH:C:\tmp\frida-devkit\windows-x86_64 /DEBUG frida-gum.lib dbghelp.lib advapi32.lib ole32.lib shell32.lib user32.lib || exit /b 1
