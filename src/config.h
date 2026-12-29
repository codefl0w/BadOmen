#pragma once

#include "omen_hw.h"
#include "rgb_anim.h"

#include <cstdint>
#include <string>

namespace badomen {

struct AppConfig {
    RgbEffect rgb_effect = RgbEffect::Static;
    uint8_t rgb_speed = 50;
    bool rgb_reverse = false;
    FourZoneColors zone_colors{{{
        {255, 0, 0},
        {15, 211, 250},
        {132, 250, 15},
        {250, 15, 132},
    }}};
    bool backlight_on = true;
    uint8_t backlight_brightness = 100;
    ThermalProfile thermal_profile = ThermalProfile::Balanced;
    bool sync_win_power = true;
    bool close_to_tray = true;
    bool start_minimized = false;
    bool translucent_ui = true;
};

// Returns %APPDATA%\BadOmen\config.ini (creates directory if needed).
std::wstring GetConfigFilePath();

// Loads/saves user settings from/to INI file.
bool LoadAppConfig(AppConfig& out);
bool SaveAppConfig(const AppConfig& cfg);

// Checks/enables/disables elevated logon autostart via Windows Task Scheduler (zero UAC at boot).
bool IsAutoStartTaskInstalled();
bool SetAutoStartTask(bool enable, const std::wstring& exe_path, std::wstring& err);

}  // namespace badomen
