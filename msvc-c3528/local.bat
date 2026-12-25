@echo off
rem Local run: set up MSVC 2022's environment, then compile every variant.
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
call "%~dp0compile_all.bat"
