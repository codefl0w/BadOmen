@echo off
setlocal

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo ERROR: Visual Studio Build Tools not found.
    exit /b 1
)

for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
    set "VSINSTALL=%%i"
)

if "%VSINSTALL%"=="" (
    echo ERROR: Could not locate MSVC installation.
    exit /b 1
)

call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1

if not exist build mkdir build

set "CORE_SRCS=src\wmi_bios.cpp src\omen_hw.cpp src\rgb_anim.cpp src\telemetry.cpp src\hid_lighting.cpp src\fan_curve.cpp src\power_governor.cpp src\nvapi_ctrl.cpp src\automation.cpp src\monitor_ddc.cpp src\config.cpp src\hub_control.cpp"
set "CORE_LIBS=wbemuuid.lib ole32.lib oleaut32.lib advapi32.lib user32.lib hid.lib setupapi.lib shell32.lib"

echo Compiling resources...
rc /nologo /fo build\badomen.res res\badomen.rc
if errorlevel 1 exit /b 1

echo Building badomen.exe (CLI)...
cl /nologo /std:c++20 /utf-8 /W4 /EHsc /O2 /DUNICODE /D_UNICODE /DNOMINMAX /Fo:build\ /Fe:build\badomen.exe ^
    %CORE_SRCS% src\cli_main.cpp build\badomen.res %CORE_LIBS%
if errorlevel 1 exit /b 1

echo Building badomen-gui.exe (Lightweight Tray GUI)...
cl /nologo /std:c++20 /utf-8 /W4 /EHsc /O2 /DUNICODE /D_UNICODE /DNOMINMAX /Fo:build\ /Fe:build\badomen-gui.exe ^
    %CORE_SRCS% src\d2d_ui.cpp src\gui_main.cpp build\badomen.res ^
    /link /SUBSYSTEM:WINDOWS %CORE_LIBS% gdi32.lib gdiplus.lib comdlg32.lib dwmapi.lib psapi.lib
if errorlevel 1 exit /b 1

echo Building badomen_tests.exe...
cl /nologo /std:c++20 /utf-8 /W4 /EHsc /O2 /DUNICODE /D_UNICODE /DNOMINMAX /Fo:build\ /Fe:build\badomen_tests.exe ^
    %CORE_SRCS% tests\test_protocol.cpp %CORE_LIBS%
if errorlevel 1 exit /b 1

echo Build succeeded: build\badomen.exe, build\badomen-gui.exe
endlocal
