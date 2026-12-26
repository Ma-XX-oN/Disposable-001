@echo off
rem Compile each repro file under each language standard with the MSVC on
rem PATH (run vcvars64.bat first), printing the compiler's whole output.
rem Usage: compile_repro.bat
setlocal enabledelayedexpansion
cd /d "%~dp0"
cl 2>&1 | findstr /C:"Version"
echo ==== cl /Bv
cl /nologo /Bv /std:c++17 /EHsc /c repro_function.cpp /Fobv.obj 2>&1 | findstr /C:"Version"
for %%s in (c++17 c++20 c++latest) do (
  for %%f in (*.cpp) do (
    echo ==== %%f /std:%%s
    cl /nologo /std:%%s /EHsc /c "%%f" /Fo"%%~nf.obj" > "%%~nf.log" 2>&1
    if !errorlevel! == 0 (
      echo PASS
    ) else (
      echo FAIL
      type "%%~nf.log"
    )
  )
)
