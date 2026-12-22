@echo off
rem Builds Driv3rMenu.exe (32-bit: binkw32.dll is x86 only).
setlocal
rem The newest Visual Studio (or Build Tools) with the C++ tools.
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" echo Visual Studio not found.& exit /b 1
set "VS="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS echo No Visual Studio with the C++ tools found.& exit /b 1
rem vcvars32.bat looks for vswhere.exe on the path.
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1
cd /d "%~dp0"
rem The D3DX headers: the NuGet package the project uses, else the DirectX SDK.
set "DX=packages\Microsoft.DXSDK.D3DX.9.29.952.8\build\native\include"
if not exist "%DX%\d3dx9.h" set "DX=%DXSDK_DIR%Include"
if not exist "%DX%\d3dx9.h" echo d3dx9.h not found: restore the NuGet packages of Driv3rMenu.sln.& exit /b 1
rem Every .cpp in this folder, the same files as in Driv3rMenu.vcxproj.
cl /nologo /MP /std:c++17 /EHsc /O2 /W4 /utf-8 /DWIN32 /D_WINDOWS /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /I"%DX%" *.cpp /Fe:Driv3rMenu.exe /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib
