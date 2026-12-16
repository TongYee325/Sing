@echo off
setlocal
cd /d "%~dp0"
for /f "usebackq tokens=*" %%v in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%v"
if not defined VS exit /b 1
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist build mkdir build
rc /nologo /fo build\sing.res sing.rc || exit /b 1
cl /nologo /std:c++20 /EHsc /O2 /fp:precise /MT /utf-8 /W4 /DUNICODE /D_UNICODE /DNOMINMAX /Ideps /Fobuild\ /Fe:Sing.exe main.cpp build\sing.res /link /manifest:embed /subsystem:windows /stack:4194304 user32.lib gdi32.lib ole32.lib uuid.lib avrt.lib comctl32.lib shell32.lib gdiplus.lib dwmapi.lib comdlg32.lib
