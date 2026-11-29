@echo off
rem Syntax and warning check of one or more source files (no link). Usage: check.cmd src\tools.cpp [src\other.cpp]
chcp 65001 >nul
setlocal
set ROOT=%~dp0
set OUT=%TEMP%\oksnap-check-%RANDOM%
mkdir "%OUT%"
if defined VCToolsInstallDir goto :msvc
set "VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VCVARS%" goto :vcvars
for /f "usebackq delims=" %%I in (`call "%%VSWHERE%%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VCVARS=%%I\VC\Auxiliary\Build\vcvars64.bat"
:vcvars
call "%VCVARS%" >nul || exit /b 1
:msvc
cl /nologo /c /std:c++20 /utf-8 /W4 /permissive- /EHsc /O1 /MT /DUNICODE /D_UNICODE /Fo"%OUT%\\" %*
set RC=%ERRORLEVEL%
rmdir /s /q "%OUT%"
exit /b %RC%
