@echo off
rem Builds and runs every tests\*Tests.cpp. Works in CI and on a PC with the Visual Studio C++ tools (MFC is not needed).
setlocal enabledelayedexpansion
cd /d "%~dp0"
where cl >nul 2>nul && goto :have_cl
for /f "usebackq delims=" %%i in (`call "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -all -latest -products * -property installationPath`) do set "VS=%%i"
if defined VS call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
where cl >nul 2>nul && goto :have_cl
echo The C++ compiler was not found (Visual Studio: "%VS%")
exit /b 1

:have_cl
set "OUT=%TEMP%\TrafficMonitorTests"
if not exist "%OUT%" mkdir "%OUT%"
set FAILED=0
for %%f in (*Tests.cpp) do (
    echo == %%~nf
    cl /nologo /EHsc /std:c++20 /utf-8 /W4 /WX "%%f" /Fo"%OUT%\%%~nf.obj" /Fe"%OUT%\%%~nf.exe" >"%OUT%\%%~nf.log" 2>&1
    if errorlevel 1 (
        type "%OUT%\%%~nf.log"
        set FAILED=1
    ) else (
        rem Not "if errorlevel 1": a crash gives a negative exit code
        "%OUT%\%%~nf.exe" || set FAILED=1
    )
)
exit /b %FAILED%
