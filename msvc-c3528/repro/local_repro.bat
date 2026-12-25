@echo off
rem Run compile_repro.bat with the local Visual Studio 2022 MSVC.
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
call "%~dp0compile_repro.bat"
