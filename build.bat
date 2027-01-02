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

if /i "%~1"=="--wx" set "BADOMEN_WX=1"
if /i "%~1"=="/WX" set "BADOMEN_WX=1"
set "WX_FLAG="
if "%BADOMEN_WX%"=="1" set "WX_FLAG=/WX"

if not exist build mkdir build
if exist build\obj rmdir /s /q build\obj
mkdir build\obj\core
mkdir build\obj\cli
mkdir build\obj\gui
mkdir build\obj\tests

set "CORE_SRCS=src\wmi_bios.cpp src\omen_hw.cpp src\rgb_anim.cpp src\telemetry.cpp src\hid_lighting.cpp src\fan_curve.cpp src\power_governor.cpp src\nvapi_ctrl.cpp src\optimizer.cpp src\automation.cpp src\monitor_ddc.cpp src\config.cpp src\hub_control.cpp"
set "CORE_LIBS=wbemuuid.lib ole32.lib oleaut32.lib advapi32.lib user32.lib hid.lib setupapi.lib shell32.lib psapi.lib taskschd.lib"
set "COMMON_FLAGS=/nologo /std:c++20 /utf-8 /W4 %WX_FLAG% /EHsc /O2 /MT /MP /Isrc /DUNICODE /D_UNICODE /DNOMINMAX"

echo Compiling resources...
rc /nologo /DBADOMEN_CLI /fo build\obj\badomen_cli.res res\badomen.rc
if errorlevel 1 exit /b 1
rc /nologo /fo build\obj\badomen_gui.res res\badomen.rc
if errorlevel 1 exit /b 1

echo Building badomen_core.lib...
cl %COMMON_FLAGS% /DNDEBUG /c /Fo:build\obj\core\ %CORE_SRCS%
if errorlevel 1 exit /b 1
lib /nologo /OUT:build\obj\badomen_core.lib build\obj\core\*.obj
if errorlevel 1 exit /b 1

echo Building badomen.exe (CLI)...
cl %COMMON_FLAGS% /DNDEBUG /Fo:build\obj\cli\ /Fe:build\badomen.exe ^
    src\cli_main.cpp build\obj\badomen_cli.res build\obj\badomen_core.lib %CORE_LIBS%
if errorlevel 1 exit /b 1

set "GUI_SRCS=src\d2d_ui.cpp src\gui\gui_worker.cpp src\gui\gui_overlays.cpp src\gui\gui_pages_core.cpp src\gui\gui_pages_sys.cpp src\gui\gui_actions.cpp src\gui_main.cpp"

echo Building badomen-gui.exe (Lightweight Tray GUI)...
cl %COMMON_FLAGS% /DNDEBUG /Fo:build\obj\gui\ /Fe:build\badomen-gui.exe ^
    %GUI_SRCS% build\obj\badomen_gui.res build\obj\badomen_core.lib ^
    /link /SUBSYSTEM:WINDOWS %CORE_LIBS% gdi32.lib gdiplus.lib comdlg32.lib dwmapi.lib
if errorlevel 1 exit /b 1

echo Building badomen_tests.exe...
cl %COMMON_FLAGS% /Fo:build\obj\tests\ /Fe:build\badomen_tests.exe ^
    tests\test_protocol.cpp build\obj\badomen_core.lib %CORE_LIBS%
if errorlevel 1 exit /b 1

echo Build succeeded: build\badomen.exe, build\badomen-gui.exe, build\badomen_tests.exe
endlocal
