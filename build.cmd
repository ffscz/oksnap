@echo off
rem Build OKSnap (x64, Release) with MSVC (Visual Studio 2019 or 2022).
rem Usage: build.cmd [output folder] [test]
rem   test = test build with hooks for the scripts in test\ (--render, --capture, --instance,
rem          OKSNAP_* logs). Never release it.
rem Keep this file ASCII only: after chcp 65001 cmd.exe misreads lines with multi-byte characters.
chcp 65001 >nul
setlocal
set ROOT=%~dp0
set OUT=%ROOT%build
set HOOKS=
if not "%~1"=="" set OUT=%~1
if /i "%~2"=="test" set HOOKS=/DOKSNAP_TESTHOOKS
if not exist "%OUT%" mkdir "%OUT%"
rem MSVC environment: already set (Developer Command Prompt), else VS 2019 Build Tools, else the latest VS via vswhere.
if defined VCToolsInstallDir goto :msvc
set "VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VCVARS%" goto :vcvars
for /f "usebackq delims=" %%I in (`call "%%VSWHERE%%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VCVARS=%%I\VC\Auxiliary\Build\vcvars64.bat"
:vcvars
call "%VCVARS%" >nul || exit /b 1
:msvc

rc /nologo /fo "%OUT%\app.res" "%ROOT%res\app.rc" || exit /b 1

cl /nologo /std:c++20 /utf-8 /W4 /WX- /permissive- /EHsc /GR- /sdl /guard:cf /guard:ehcont /O1 /Os /GL /Gy /Gw /MT /DUNICODE /D_UNICODE %HOOKS% ^
   /Fo"%OUT%\\" /Fe"%OUT%\OKSnap.exe" ^
   "%ROOT%src\*.cpp" "%OUT%\app.res" ^
   /link /LTCG /OPT:REF /OPT:ICF /GUARD:CF /guard:ehcont /CETCOMPAT /SUBSYSTEM:WINDOWS /MANIFEST:NO /DEPENDENTLOADFLAG:0x800 ^
   user32.lib gdi32.lib shell32.lib ole32.lib oleaut32.lib comctl32.lib dwmapi.lib shcore.lib shlwapi.lib windowscodecs.lib advapi32.lib bcrypt.lib uuid.lib gdiplus.lib uxtheme.lib winmm.lib comdlg32.lib winspool.lib || exit /b 1

echo.
for %%F in ("%OUT%\OKSnap.exe") do echo Hotovo: %%~fF (%%~zF B)
endlocal
