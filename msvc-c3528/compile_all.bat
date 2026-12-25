@echo off
rem Compile each variant with the MSVC on PATH (run vcvars64.bat first) and
rem report which compile. Usage: compile_all.bat
setlocal enabledelayedexpansion
cd /d "%~dp0"
cl 2>&1 | findstr /C:"Version"
for %%f in (*.cpp) do (
  cl /nologo /std:c++17 /EHsc /c "%%f" /Fo"%%~nf.obj" > "%%~nf.log" 2>&1
  if !errorlevel! == 0 (
    echo PASS %%f
  ) else (
    echo FAIL %%f
    findstr /C:"error" "%%~nf.log"
  )
)
