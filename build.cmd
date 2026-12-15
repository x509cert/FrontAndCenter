@echo off
setlocal
cd /d "%~dp0"

set SRC=FrontAndCenter.c
set OUT=FrontAndCenter.exe

rem --- Use cl.exe if already in PATH (Developer Command Prompt) ---
where cl >nul 2>&1 && goto :msvc

rem --- Otherwise locate Visual Studio via vswhere and load the x64 environment ---
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq delims=" %%i in (`"%VSWHERE%" -prerelease -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
)
if defined VSDIR (
    call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
    goto :msvc
)

rem --- Fall back to MinGW gcc ---
where gcc >nul 2>&1 && goto :mingw

echo ERROR: No compiler found. Install Visual Studio Build Tools (C++) or MinGW-w64.
exit /b 1

:msvc
echo Building with MSVC...
rc /nologo FrontAndCenter.rc
if errorlevel 1 goto :fail
cl /nologo /W4 /O2 /MT /LD FrontAndCenterHook.c /Fe:FrontAndCenterTaskbarHook-v2-x64.dll user32.lib
if errorlevel 1 goto :fail
cl /nologo /W4 /O2 /MT %SRC% FrontAndCenter.res /Fe:%OUT% user32.lib shell32.lib advapi32.lib /link /SUBSYSTEM:WINDOWS
if errorlevel 1 goto :fail
if /i "%PROCESSOR_ARCHITECTURE%"=="ARM64" goto :arm64
if /i "%PROCESSOR_ARCHITEW6432%"=="ARM64" goto :arm64
goto :x86

:arm64
call "%VCINSTALLDIR%Auxiliary\Build\vcvarsall.bat" x64_arm64 >nul
if errorlevel 1 goto :fail
cl /nologo /W4 /O2 /MT /LD FrontAndCenterHook.c /Fe:FrontAndCenterTaskbarHook-v2-arm64.dll user32.lib
if errorlevel 1 goto :fail
cl /nologo /W4 /O2 /MT %SRC% FrontAndCenter.res /Fe:FrontAndCenter-arm64.exe user32.lib shell32.lib advapi32.lib /link /SUBSYSTEM:WINDOWS
if errorlevel 1 goto :fail

:x86
set "X86_HOST=x64_x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="ARM64" set "X86_HOST=arm64_x86"
if /i "%PROCESSOR_ARCHITEW6432%"=="ARM64" set "X86_HOST=arm64_x86"
call "%VCINSTALLDIR%Auxiliary\Build\vcvarsall.bat" %X86_HOST% >nul
if errorlevel 1 goto :fail
cl /nologo /W4 /O2 /MT /LD FrontAndCenterHook.c /Fe:FrontAndCenterTaskbarHook-v2-x86.dll user32.lib /link /EXPORT:MinimizeHookProc=_MinimizeHookProc@12
if errorlevel 1 goto :fail
cl /nologo /W4 /O2 /MT %SRC% FrontAndCenter.res /Fe:FrontAndCenter-x86.exe user32.lib shell32.lib advapi32.lib /link /SUBSYSTEM:WINDOWS
if errorlevel 1 goto :fail

:msvc-clean
del /q *.obj 2>nul
del /q FrontAndCenter.res 2>nul
del /q FrontAndCenterTaskbarHook-v2-x64.lib FrontAndCenterTaskbarHook-v2-x64.exp FrontAndCenterTaskbarHook-v2-arm64.lib FrontAndCenterTaskbarHook-v2-arm64.exp FrontAndCenterTaskbarHook-v2-x86.lib FrontAndCenterTaskbarHook-v2-x86.exp 2>nul
goto :ok

:mingw
echo Building with MinGW...
if /i "%PROCESSOR_ARCHITECTURE%"=="ARM64" goto :arm64-unsupported
if /i "%PROCESSOR_ARCHITEW6432%"=="ARM64" goto :arm64-unsupported
windres --target=pe-x86-64 FrontAndCenter.rc -O coff -o FrontAndCenter-res.o
if errorlevel 1 goto :fail
gcc -m64 -O2 -Wall -Wextra -shared -static-libgcc FrontAndCenterHook.c -o FrontAndCenterTaskbarHook-v2-x64.dll
if errorlevel 1 goto :fail
gcc -m64 -O2 -Wall -Wextra -municode -mwindows -s %SRC% FrontAndCenter-res.o -o %OUT% -lshell32 -ladvapi32
if errorlevel 1 goto :fail
gcc -m32 -O2 -Wall -Wextra -shared -static-libgcc FrontAndCenterHook.c -o FrontAndCenterTaskbarHook-v2-x86.dll -Wl,--kill-at
if errorlevel 1 goto :fail
windres --target=pe-i386 FrontAndCenter.rc -O coff -o FrontAndCenter-res.o
if errorlevel 1 goto :fail
gcc -m32 -O2 -Wall -Wextra -municode -mwindows -s %SRC% FrontAndCenter-res.o -o FrontAndCenter-x86.exe -lshell32 -ladvapi32
if errorlevel 1 goto :fail
del /q FrontAndCenter-res.o 2>nul
goto :ok

:arm64-unsupported
echo ERROR: Use MSVC with the ARM64 C++ tools to build both ARM64 and x64 hooks.
goto :fail

:ok
echo.
echo Built %OUT%
exit /b 0

:fail
echo.
echo BUILD FAILED
exit /b 1
