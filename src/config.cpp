// Within a thousand blurry memories, yours are the only thing that shines bright
// Your eyes will forever be my guide and compass
// And your voice forever my lullaby
// What takes me home

#include "config.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cstdio>

namespace badomen {

namespace {

constexpr const wchar_t* kTaskName = L"BadOmenTray";

bool RunProcessHidden(const std::wstring& cmdline, DWORD& out_exit_code) {
    out_exit_code = 1;
    std::wstring mutable_cmd = cmdline;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    WaitForSingleObject(pi.hProcess, 8000);
    GetExitCodeProcess(pi.hProcess, &out_exit_code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return true;
}

}  // namespace

std::wstring GetConfigFilePath() {
    wchar_t appdata[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appdata))) {
        std::wstring dir = std::wstring(appdata) + L"\\BadOmen";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\config.ini";
    }
    return L"badomen.ini";
}

bool LoadAppConfig(AppConfig& out) {
    std::wstring path = GetConfigFilePath();
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return false;
    }

    wchar_t buf[64]{};
    GetPrivateProfileStringW(L"Lighting", L"Effect", L"static", buf, 64, path.c_str());
    RgbEffect eff = RgbEffect::Static;
    if (ParseRgbEffect(buf, eff)) out.rgb_effect = eff;

    out.rgb_speed = static_cast<uint8_t>(std::clamp<UINT>(
        GetPrivateProfileIntW(L"Lighting", L"Speed", 50, path.c_str()), 5u, 100u));
    out.rgb_reverse = GetPrivateProfileIntW(L"Lighting", L"Reverse", 0, path.c_str()) != 0;
    out.backlight_on = GetPrivateProfileIntW(L"Lighting", L"BacklightOn", 1, path.c_str()) != 0;
    out.backlight_brightness = static_cast<uint8_t>(std::clamp<UINT>(
        GetPrivateProfileIntW(L"Lighting", L"Brightness", 100, path.c_str()), 0u, 100u));
    out.backlight_idle_off = GetPrivateProfileIntW(L"Lighting", L"IdleAutoOff", 0, path.c_str()) != 0;

    const wchar_t* keys[4] = {L"Zone0", L"Zone1", L"Zone2", L"Zone3"};
    for (int i = 0; i < 4; ++i) {
        GetPrivateProfileStringW(L"Lighting", keys[i], L"", buf, 64, path.c_str());
        RgbColor c{};
        if (ParseHexColor(buf, c)) out.zone_colors.zones[i] = c;
    }

    GetPrivateProfileStringW(L"Performance", L"Profile", L"balanced", buf, 64, path.c_str());
    ThermalProfile prof = ThermalProfile::Balanced;
    if (ParseThermalProfile(buf, prof)) out.thermal_profile = prof;

    out.sync_win_power = GetPrivateProfileIntW(L"Performance", L"SyncWinPower", 1, path.c_str()) != 0;
    out.close_to_tray = GetPrivateProfileIntW(L"General", L"CloseToTray", 1, path.c_str()) != 0;
    out.start_minimized = GetPrivateProfileIntW(L"General", L"StartMinimized", 0, path.c_str()) != 0;
    out.translucent_ui = GetPrivateProfileIntW(L"General", L"TranslucentUI", 1, path.c_str()) != 0;

    // Custom fan curve
    out.fan_curve_enabled = GetPrivateProfileIntW(L"FanCurve", L"Enabled", 0, path.c_str()) != 0;
    wchar_t curve_buf[128]{};
    GetPrivateProfileStringW(L"FanCurve", L"Points", L"", curve_buf, 128, path.c_str());
    FanCurvePoints parsed_curve{};
    if (ParseFanCurve(curve_buf, parsed_curve)) {
        out.fan_curve_points = parsed_curve;
    } else {
        out.fan_curve_points = GetFanCurvePreset(FanCurvePreset::Balanced);
    }

    // Smart automation
    out.automation.auto_hz_on_battery = GetPrivateProfileIntW(L"Automation", L"AutoHzOnBattery", 0, path.c_str()) != 0;
    out.automation.ac_refresh_hz = GetPrivateProfileIntW(L"Automation", L"AcRefreshHz", 0, path.c_str());
    out.automation.battery_refresh_hz = GetPrivateProfileIntW(L"Automation", L"BatteryRefreshHz", 0, path.c_str());
    out.automation.auto_eco_on_battery = GetPrivateProfileIntW(L"Automation", L"AutoEcoOnBattery", 0, path.c_str()) != 0;
    out.automation.game_boost_enabled = GetPrivateProfileIntW(L"Automation", L"GameBoostEnabled", 0, path.c_str()) != 0;
    GetPrivateProfileStringW(L"Automation", L"GameBoostProfile", L"performance", buf, 64, path.c_str());
    ThermalProfile boost_prof = ThermalProfile::Performance;
    if (ParseThermalProfile(buf, boost_prof) &&
        (boost_prof == ThermalProfile::Performance || boost_prof == ThermalProfile::Unleashed)) {
        out.automation.game_boost_profile = boost_prof;
    }
    wchar_t exes_buf[1024]{};
    DWORD exes_len = GetPrivateProfileStringW(L"Automation", L"GameBoostExes", L"", exes_buf, 1024, path.c_str());
    if (exes_len > 0) {
        out.automation.game_boost_exes = exes_buf;
    }

    // Floating Vitals HUD
    out.vitals_hud_enabled = GetPrivateProfileIntW(L"VitalsHud", L"Enabled", 0, path.c_str()) != 0;
    out.vitals_hud_corner = static_cast<uint8_t>(std::clamp<UINT>(
        GetPrivateProfileIntW(L"VitalsHud", L"Corner", 1, path.c_str()), 0u, 3u));

    // BIOS Unleashed CPU power sliders
    out.bios_power.pl1_watts = static_cast<uint16_t>(std::clamp<UINT>(
        GetPrivateProfileIntW(L"BiosPower", L"Pl1Watts", 65, path.c_str()), 15u, 200u));
    out.bios_power.pl2_watts = static_cast<uint16_t>(std::clamp<UINT>(
        GetPrivateProfileIntW(L"BiosPower", L"Pl2Watts", 95, path.c_str()), 25u, 240u));
    out.bios_power.pl4_watts = static_cast<uint16_t>(std::clamp<UINT>(
        GetPrivateProfileIntW(L"BiosPower", L"Pl4Watts", 140, path.c_str()), 60u, 300u));
    out.bios_power.icc_max_amps = static_cast<uint16_t>(std::clamp<UINT>(
        GetPrivateProfileIntW(L"BiosPower", L"IccMaxAmps", 140, path.c_str()), 60u, 240u));
    out.load_line_level = static_cast<uint8_t>(std::clamp<UINT>(
        GetPrivateProfileIntW(L"BiosPower", L"LoadLineLevel", 0, path.c_str()), 0u, 15u));

    // Adaptive Power Governor
    out.adaptive_power.enabled = GetPrivateProfileIntW(L"AdaptivePower", L"Enabled", 1, path.c_str()) != 0;
    out.adaptive_power.unleashed_surface_temp_c = static_cast<uint8_t>(std::clamp<UINT>(
        GetPrivateProfileIntW(L"AdaptivePower", L"UnleashedSurfaceTempC", 54, path.c_str()), 42u, 54u));
    out.adaptive_power.max_battery_drain_pct = static_cast<uint8_t>(std::clamp<UINT>(
        GetPrivateProfileIntW(L"AdaptivePower", L"MaxBatteryDrainPct", 20, path.c_str()), 10u, 40u));

    // Driverless NVAPI GPU tuning & Eco 60 FPS cap
    out.gpu_tuning.eco_fps_cap_enabled = GetPrivateProfileIntW(L"GpuTuning", L"EcoFpsCap", 0, path.c_str()) != 0;
    out.gpu_tuning.eco_fps_cap_active = GetPrivateProfileIntW(L"GpuTuning", L"EcoFpsCapActive", 0, path.c_str()) != 0;
    out.gpu_tuning.saved_pre_eco_fps = GetPrivateProfileIntW(L"GpuTuning", L"SavedPreEcoFps", 0, path.c_str());
    out.gpu_tuning.core_offset_mhz = std::clamp<int>(
        static_cast<int>(GetPrivateProfileIntW(L"GpuTuning", L"CoreOffsetMhz", 0, path.c_str())), -250, 250);
    out.gpu_tuning.mem_offset_mhz = std::clamp<int>(
        static_cast<int>(GetPrivateProfileIntW(L"GpuTuning", L"MemOffsetMhz", 0, path.c_str())), -500, 1000);

    out.clean_creek_dirty = GetPrivateProfileIntW(L"CleanCreek", L"Active", 0, path.c_str()) != 0;
    return true;
}

bool SaveAppConfig(const AppConfig& cfg) {
    std::wstring path = GetConfigFilePath();

    auto write_int = [&](const wchar_t* sec, const wchar_t* key, int val) {
        std::wstring s = std::to_wstring(val);
        WritePrivateProfileStringW(sec, key, s.c_str(), path.c_str());
    };

    const wchar_t* eff_key = L"static";
    switch (cfg.rgb_effect) {
        case RgbEffect::RainbowWave:   eff_key = L"wave"; break;
        case RgbEffect::Breathing:     eff_key = L"breathe"; break;
        case RgbEffect::ColorCycle:    eff_key = L"cycle"; break;
        case RgbEffect::Scanner:       eff_key = L"scanner"; break;
        case RgbEffect::Fire:          eff_key = L"fire"; break;
        case RgbEffect::CyberWave:     eff_key = L"cyber"; break;
        case RgbEffect::Starlight:     eff_key = L"starlight"; break;
        case RgbEffect::ThermalVitals: eff_key = L"thermal"; break;
        default:                       eff_key = L"static"; break;
    }
    WritePrivateProfileStringW(L"Lighting", L"Effect", eff_key, path.c_str());
    write_int(L"Lighting", L"Speed", cfg.rgb_speed);
    write_int(L"Lighting", L"Reverse", cfg.rgb_reverse ? 1 : 0);
    write_int(L"Lighting", L"BacklightOn", cfg.backlight_on ? 1 : 0);
    write_int(L"Lighting", L"Brightness", cfg.backlight_brightness);
    write_int(L"Lighting", L"IdleAutoOff", cfg.backlight_idle_off ? 1 : 0);

    const wchar_t* keys[4] = {L"Zone0", L"Zone1", L"Zone2", L"Zone3"};
    for (int i = 0; i < 4; ++i) {
        std::wstring hex = FormatHexColor(cfg.zone_colors.zones[i]);
        WritePrivateProfileStringW(L"Lighting", keys[i], hex.c_str(), path.c_str());
    }

    WritePrivateProfileStringW(L"Performance", L"Profile", ThermalProfileName(cfg.thermal_profile), path.c_str());
    write_int(L"Performance", L"SyncWinPower", cfg.sync_win_power ? 1 : 0);
    write_int(L"General", L"CloseToTray", cfg.close_to_tray ? 1 : 0);
    write_int(L"General", L"StartMinimized", cfg.start_minimized ? 1 : 0);
    write_int(L"General", L"TranslucentUI", cfg.translucent_ui ? 1 : 0);

    // Custom fan curve
    write_int(L"FanCurve", L"Enabled", cfg.fan_curve_enabled ? 1 : 0);
    std::wstring curve_str = FormatFanCurve(cfg.fan_curve_points);
    WritePrivateProfileStringW(L"FanCurve", L"Points", curve_str.c_str(), path.c_str());

    // Smart automation
    write_int(L"Automation", L"AutoHzOnBattery", cfg.automation.auto_hz_on_battery ? 1 : 0);
    write_int(L"Automation", L"AcRefreshHz", static_cast<int>(cfg.automation.ac_refresh_hz));
    write_int(L"Automation", L"BatteryRefreshHz", static_cast<int>(cfg.automation.battery_refresh_hz));
    write_int(L"Automation", L"AutoEcoOnBattery", cfg.automation.auto_eco_on_battery ? 1 : 0);
    write_int(L"Automation", L"GameBoostEnabled", cfg.automation.game_boost_enabled ? 1 : 0);
    WritePrivateProfileStringW(L"Automation", L"GameBoostProfile",
                               ThermalProfileName(cfg.automation.game_boost_profile), path.c_str());
    WritePrivateProfileStringW(L"Automation", L"GameBoostExes",
                               cfg.automation.game_boost_exes.c_str(), path.c_str());

    // Floating Vitals HUD
    write_int(L"VitalsHud", L"Enabled", cfg.vitals_hud_enabled ? 1 : 0);
    write_int(L"VitalsHud", L"Corner", cfg.vitals_hud_corner);

    // BIOS Unleashed CPU power sliders
    write_int(L"BiosPower", L"Pl1Watts", cfg.bios_power.pl1_watts);
    write_int(L"BiosPower", L"Pl2Watts", cfg.bios_power.pl2_watts);
    write_int(L"BiosPower", L"Pl4Watts", cfg.bios_power.pl4_watts);
    write_int(L"BiosPower", L"IccMaxAmps", cfg.bios_power.icc_max_amps);
    write_int(L"BiosPower", L"LoadLineLevel", cfg.load_line_level);

    // Adaptive Power Governor
    write_int(L"AdaptivePower", L"Enabled", cfg.adaptive_power.enabled ? 1 : 0);
    write_int(L"AdaptivePower", L"UnleashedSurfaceTempC", cfg.adaptive_power.unleashed_surface_temp_c);
    write_int(L"AdaptivePower", L"MaxBatteryDrainPct", cfg.adaptive_power.max_battery_drain_pct);

    // Driverless NVAPI GPU tuning & Eco 60 FPS cap
    write_int(L"GpuTuning", L"EcoFpsCap", cfg.gpu_tuning.eco_fps_cap_enabled ? 1 : 0);
    write_int(L"GpuTuning", L"EcoFpsCapActive", cfg.gpu_tuning.eco_fps_cap_active ? 1 : 0);
    write_int(L"GpuTuning", L"SavedPreEcoFps", static_cast<int>(cfg.gpu_tuning.saved_pre_eco_fps));
    write_int(L"GpuTuning", L"CoreOffsetMhz", cfg.gpu_tuning.core_offset_mhz);
    write_int(L"GpuTuning", L"MemOffsetMhz", cfg.gpu_tuning.mem_offset_mhz);
    return true;
}

bool SetCleanCreekDirtyFlag(bool dirty) {
    std::wstring path = GetConfigFilePath();
    return WritePrivateProfileStringW(L"CleanCreek", L"Active", dirty ? L"1" : L"0", path.c_str()) != FALSE;
}

bool GetCleanCreekDirtyFlag() {
    std::wstring path = GetConfigFilePath();
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    return GetPrivateProfileIntW(L"CleanCreek", L"Active", 0, path.c_str()) != 0;
}

bool IsAutoStartTaskInstalled() {
    DWORD rc = 1;
    std::wstring cmd = std::wstring(L"schtasks.exe /Query /TN \"") + kTaskName + L"\"";
    return RunProcessHidden(cmd, rc) && rc == 0;
}

bool SetAutoStartTask(bool enable, const std::wstring& exe_path, std::wstring& err) {
    if (!IsProcessElevated()) {
        err = L"Administrator privileges are required to register/remove the elevated startup task.";
        return false;
    }

    DWORD rc = 1;
    if (enable) {
        std::wstring cmd = L"schtasks.exe /Create /TN \"" + std::wstring(kTaskName) +
                           L"\" /TR \"\\\"" + exe_path + L"\\\" --tray\" /SC ONLOGON /RL HIGHEST /F";
        if (!RunProcessHidden(cmd, rc) || rc != 0) {
            err = L"Failed to create scheduled startup task (exit code " + std::to_wstring(rc) + L").";
            return false;
        }
        return true;
    } else {
        std::wstring cmd = L"schtasks.exe /Delete /TN \"" + std::wstring(kTaskName) + L"\" /F";
        if (!RunProcessHidden(cmd, rc) || rc != 0) {
            err = L"Failed to delete scheduled startup task (exit code " + std::to_wstring(rc) + L").";
            return false;
        }
        return true;
    }
}

}  // namespace badomen
