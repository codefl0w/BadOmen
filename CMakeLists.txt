cmake_minimum_required(VERSION 3.20)
project(BadOmen LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(BADOMEN_WARNINGS_AS_ERRORS "Treat compiler warnings as errors (/WX)" OFF)

add_library(badomen_core STATIC
    src/wmi_bios.cpp
    src/omen_hw.cpp
    src/rgb_anim.cpp
    src/telemetry.cpp
    src/hid_lighting.cpp
    src/fan_curve.cpp
    src/power_governor.cpp
    src/nvapi_ctrl.cpp
    src/optimizer.cpp
    src/automation.cpp
    src/monitor_ddc.cpp
    src/config.cpp
    src/hub_control.cpp
)
target_include_directories(badomen_core PUBLIC src)
target_compile_definitions(badomen_core PUBLIC UNICODE _UNICODE NOMINMAX)
target_link_libraries(badomen_core PUBLIC wbemuuid ole32 oleaut32 advapi32 user32 hid setupapi shell32 psapi taskschd)

if(MSVC)
    target_compile_options(badomen_core PUBLIC $<$<COMPILE_LANGUAGE:CXX>:/utf-8 /W4 /EHsc>)
    if(BADOMEN_WARNINGS_AS_ERRORS)
        target_compile_options(badomen_core PUBLIC $<$<COMPILE_LANGUAGE:CXX>:/WX>)
    endif()
endif()

add_executable(badomen src/cli_main.cpp res/badomen.rc)
target_compile_definitions(badomen PRIVATE BADOMEN_CLI)
target_link_libraries(badomen PRIVATE badomen_core)

add_executable(badomen-gui WIN32
    src/d2d_ui.cpp
    src/gui/gui_worker.cpp
    src/gui/gui_overlays.cpp
    src/gui/gui_pages_core.cpp
    src/gui/gui_pages_sys.cpp
    src/gui/gui_actions.cpp
    src/gui_main.cpp
    res/badomen.rc
)
target_link_libraries(badomen-gui PRIVATE badomen_core gdi32 gdiplus comdlg32 dwmapi)

add_executable(badomen_tests tests/test_protocol.cpp)
target_link_libraries(badomen_tests PRIVATE badomen_core)

enable_testing()
add_test(NAME badomen_tests COMMAND badomen_tests)
