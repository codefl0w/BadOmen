// oh to be missed

#pragma once


#include "automation.h"
#include "fan_curve.h"
#include "nvapi_ctrl.h"
#include "omen_hw.h"
#include "optimizer.h"
#include "power_governor.h"
#include "rgb_anim.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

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
    bool backlight_idle_off = false;
    ThermalProfile thermal_profile = ThermalProfile::Balanced;
    bool sync_win_power = true;
    bool close_to_tray = true;
    bool start_minimized = false;
    bool translucent_ui = true;

    // Custom fan curve (4 named editable profiles + active curve mirror)
    bool fan_curve_enabled = false;
    FanCurveProfileBank fan_curve_bank = GetDefaultFanCurveBank();
    FanCurvePoints fan_curve_points = GetFanCurvePreset(FanCurvePreset::Balanced);

    // Battery / AC & Game automation
    AutomationConfig automation{};

    // Floating always-on-top Vitals HUD (corner: 0=TopLeft, 1=TopRight, 2=BottomLeft, 3=BottomRight)
    bool vitals_hud_enabled = false;
    uint8_t vitals_hud_corner = 1;

    // BIOS Unleashed CPU power slider preferences (applied manually by user)
    BiosPowerLimits bios_power{};
    uint8_t load_line_level = 0;  // 0 = BIOS default / untouched

    // Closed-loop AC Adaptive Power Governor (IR surface temp, GPU power sharing, battery drain)
    AdaptivePowerConfig adaptive_power{};

    // Driverless NVAPI GPU tuning & Eco 60 FPS cap
    GpuTuningConfig gpu_tuning{};

    // Native System Optimizer category selection bitmask
    uint32_t optimizer_clean_mask = kDefaultCleanMask;

    // CleanCreek reverse-fan crash-recovery dirty flag
    bool clean_creek_dirty = false;
};

// Returns %APPDATA%\BadOmen\config.ini (creates directory if needed; cached).
std::wstring GetConfigFilePath();

// Loads/saves user settings from/to INI file atomically (mutex-serialized).
bool LoadAppConfig(AppConfig& out);
bool SaveAppConfig(const AppConfig& cfg);
bool LoadAppConfigFromPath(const std::wstring& path, AppConfig& out);
bool SaveAppConfigToPath(const std::wstring& path, const AppConfig& cfg);

// Thread-safe runtime state persistence (serialized with config mutex, never clobbered by SaveAppConfig).
bool SaveEcoFpsState(bool active, uint32_t saved_pre_eco_fps);
bool SaveBacklightState(bool enabled, uint8_t brightness);

// Updates/reads only the CleanCreek crash-recovery flag in config.ini.
bool SetCleanCreekDirtyFlag(bool dirty);
bool GetCleanCreekDirtyFlag();

// Thread-safe atomic INI helpers for auxiliary sections (e.g. [OfficialHubBackup]).
std::wstring ReadConfigValue(const wchar_t* section, const wchar_t* key, const wchar_t* default_val = L"");
int ReadConfigInt(const wchar_t* section, const wchar_t* key, int default_val = 0);
bool WriteConfigValue(const wchar_t* section, const wchar_t* key, const wchar_t* value);
bool WriteConfigBatch(
    const wchar_t* section,
    const std::vector<std::pair<std::wstring, std::wstring>>& updates,
    const std::vector<std::wstring>& removals = {});

// Checks/enables/disables elevated logon autostart via native Windows Task Scheduler 2.0 COM (zero UAC at boot).
bool IsAutoStartTaskInstalled();
bool SetAutoStartTask(bool enable, const std::wstring& exe_path, std::wstring& err);

}  // namespace badomen
