cmake_minimum_required(VERSION 3.20)
project(BadOmen LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(badomen_core STATIC
    src/wmi_bios.cpp
    src/omen_hw.cpp
    src/rgb_anim.cpp
    src/telemetry.cpp
    src/hid_lighting.cpp
    src/fan_curve.cpp
    src/power_governor.cpp
    src/nvapi_ctrl.cpp
    src/automation.cpp
    src/monitor_ddc.cpp
    src/config.cpp
    src/hub_control.cpp
)
target_include_directories(badomen_core PUBLIC src)
target_compile_definitions(badomen_core PUBLIC UNICODE _UNICODE NOMINMAX)
target_link_libraries(badomen_core PUBLIC wbemuuid ole32 oleaut32 advapi32 user32 hid setupapi shell32)

if(MSVC)
    target_compile_options(badomen_core PUBLIC $<$<COMPILE_LANGUAGE:CXX>:/utf-8 /W4 /EHsc>)
endif()

add_executable(badomen src/cli_main.cpp res/badomen.rc)
target_link_libraries(badomen PRIVATE badomen_core)

add_executable(badomen-gui WIN32 src/d2d_ui.cpp src/gui_main.cpp res/badomen.rc)
target_link_libraries(badomen-gui PRIVATE badomen_core gdi32 gdiplus comdlg32 dwmapi psapi)

add_executable(badomen_tests tests/test_protocol.cpp)
target_link_libraries(badomen_tests PRIVATE badomen_core)
