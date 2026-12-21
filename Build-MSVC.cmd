@echo off
setlocal EnableExtensions DisableDelayedExpansion
cd /d "%~dp0"
if /I "%VSCMD_ARG_TGT_ARCH%"=="x64" goto ready
set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSW%" goto novs
set "DEV="
for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "DEV=%%i"
if not defined DEV goto novs
call "%DEV%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
if errorlevel 1 goto novs
:ready
where cl.exe || goto novs
set "B=build\msvc"
set "PKG=%B%\KASANE.vst3"
set "BIN=%PKG%\Contents\x86_64-win"
if not exist "%BIN%" mkdir "%BIN%"
if not exist "%BIN%" goto failed
set "FLAGS=/nologo /std:c++17 /Zc:__cplusplus /utf-8 /EHsc /O2 /fp:precise /MT /W4 /D_CRT_SECURE_NO_WARNINGS /Ithird_party"
cl.exe %FLAGS% /LD /Fo"%B%\Plugin.obj" src\Plugin.cpp /link /MACHINE:X64 /OUT:"%BIN%\KASANE.vst3" /IMPLIB:"%B%\KASANE.lib" /DYNAMICBASE /NXCOMPAT
if errorlevel 1 goto failed
copy /y third_party\pluginterfaces\LICENSE.txt "%PKG%\Contents\Steinberg-MIT.txt" >nul || goto failed
cl.exe %FLAGS% /Fo"%B%\Host.obj" /Fe"%B%\KasaneHost.exe" tests\host.cpp /link /MACHINE:X64 user32.lib gdi32.lib
if errorlevel 1 goto failed
"%B%\KasaneHost.exe" ".\%BIN%\KASANE.vst3" >"%B%\msvc-test.txt" 2>&1
if errorlevel 1 goto msvcfail
type "%B%\msvc-test.txt"
certutil -hashfile "%BIN%\KASANE.vst3" SHA256 >"%B%\msvc-sha256.txt"
if "%~1"=="" goto done
if not exist "%~f1" goto failed
"%~f1" "%CD%\%PKG%" >"%B%\validator-msvc.txt" 2>&1
if errorlevel 1 goto failed
:done
echo MSVC build and host checks finished. Output in %B%. No install performed.
if "%~1"=="" echo Official validator was not supplied. This is not validator certification.
exit /b 0
:msvcfail
type "%B%\msvc-test.txt"
goto failed
:novs
echo Run from an x64 Native Tools prompt for Visual Studio with Desktop C++ installed.
exit /b 2
:failed
echo Build or test failed. Inspect build\msvc logs.
exit /b 1
