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
#include <utility>
#include <vector>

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
    static const std::wstring cached_path = []() -> std::wstring {
        wchar_t appdata[MAX_PATH]{};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appdata))) {
            std::wstring dir = std::wstring(appdata) + L"\\BadOmen";
            CreateDirectoryW(dir.c_str(), nullptr);
            return dir + L"\\config.ini";
        }
        return L"badomen.ini";
    }();
    return cached_path;
}

namespace {

struct IniSectionReader {
    std::vector<std::pair<std::wstring, std::wstring>> kv;

    void Load(const std::wstring& path, const wchar_t* section) {
        kv.clear();
        std::vector<wchar_t> buf(2048, L'\0');
        DWORD len = 0;
        for (;;) {
            len = GetPrivateProfileSectionW(section, buf.data(), static_cast<DWORD>(buf.size()), path.c_str());
            if (len < buf.size() - 2 || buf.size() >= 65536) break;
            buf.resize(buf.size() * 2, L'\0');
        }
        const wchar_t* p = buf.data();
        const wchar_t* end = buf.data() + len;
        while (p < end && *p) {
            std::wstring entry(p);
            size_t eq = entry.find(L'=');
            if (eq != std::wstring::npos && eq > 0) {
                kv.emplace_back(entry.substr(0, eq), entry.substr(eq + 1));
            }
            p += entry.size() + 1;
        }
    }

    const wchar_t* GetStr(const wchar_t* key, const wchar_t* def_val) const {
        for (const auto& pair : kv) {
            if (_wcsicmp(pair.first.c_str(), key) == 0) return pair.second.c_str();
        }
        return def_val;
    }

    UINT GetInt(const wchar_t* key, UINT def_val) const {
        const wchar_t* s = GetStr(key, nullptr);
        if (!s || !*s) return def_val;
        wchar_t* end = nullptr;
        long v = wcstol(s, &end, 10);
        return (end && end != s) ? static_cast<UINT>(v) : def_val;
    }
};

struct IniSectionWriter {
    std::wstring buf;

    void AddStr(const wchar_t* key, const wchar_t* val) {
        buf += key;
        buf += L'=';
        buf += val ? val : L"";
        buf.push_back(L'\0');
    }

    void AddInt(const wchar_t* key, int val) {
        wchar_t num[24];
        swprintf_s(num, L"%d", val);
        AddStr(key, num);
    }

    bool Flush(const std::wstring& path, const wchar_t* section) {
        buf.push_back(L'\0');
        bool ok = WritePrivateProfileSectionW(section, buf.c_str(), path.c_str()) != FALSE;
        buf.clear();
        return ok;
    }
};

}  // namespace

bool LoadAppConfig(AppConfig& out) {
    std::wstring path = GetConfigFilePath();
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return false;
    }

    IniSectionReader sec;

    // [Lighting] (1 section read instead of 10 individual INI parses)
    sec.Load(path, L"Lighting");
    RgbEffect eff = RgbEffect::Static;
    if (ParseRgbEffect(sec.GetStr(L"Effect", L"static"), eff)) out.rgb_effect = eff;
    out.rgb_speed = static_cast<uint8_t>(std::clamp<UINT>(sec.GetInt(L"Speed", 50), 5u, 100u));
    out.rgb_reverse = sec.GetInt(L"Reverse", 0) != 0;
    out.backlight_on = sec.GetInt(L"BacklightOn", 1) != 0;
    out.backlight_brightness = static_cast<uint8_t>(std::clamp<UINT>(sec.GetInt(L"Brightness", 100), 0u, 100u));
    out.backlight_idle_off = sec.GetInt(L"IdleAutoOff", 0) != 0;
    const wchar_t* keys[4] = {L"Zone0", L"Zone1", L"Zone2", L"Zone3"};
    for (int i = 0; i < 4; ++i) {
        RgbColor c{};
        if (ParseHexColor(sec.GetStr(keys[i], L""), c)) out.zone_colors.zones[i] = c;
    }

    // [Performance]
    sec.Load(path, L"Performance");
    ThermalProfile prof = ThermalProfile::Balanced;
    if (ParseThermalProfile(sec.GetStr(L"Profile", L"balanced"), prof)) out.thermal_profile = prof;
    out.sync_win_power = sec.GetInt(L"SyncWinPower", 1) != 0;

    // [General]
    sec.Load(path, L"General");
    out.close_to_tray = sec.GetInt(L"CloseToTray", 1) != 0;
    out.start_minimized = sec.GetInt(L"StartMinimized", 0) != 0;
    out.translucent_ui = sec.GetInt(L"TranslucentUI", 1) != 0;

    // [FanCurve]
    sec.Load(path, L"FanCurve");
    out.fan_curve_enabled = sec.GetInt(L"Enabled", 0) != 0;
    FanCurvePoints parsed_curve{};
    if (ParseFanCurve(sec.GetStr(L"Points", L""), parsed_curve)) {
        out.fan_curve_points = parsed_curve;
    } else {
        out.fan_curve_points = GetFanCurvePreset(FanCurvePreset::Balanced);
    }

    // [Automation]
    sec.Load(path, L"Automation");
    out.automation.auto_hz_on_battery = sec.GetInt(L"AutoHzOnBattery", 0) != 0;
    out.automation.ac_refresh_hz = sec.GetInt(L"AcRefreshHz", 0);
    out.automation.battery_refresh_hz = sec.GetInt(L"BatteryRefreshHz", 0);
    out.automation.auto_eco_on_battery = sec.GetInt(L"AutoEcoOnBattery", 0) != 0;
    out.automation.game_boost_enabled = sec.GetInt(L"GameBoostEnabled", 0) != 0;
    ThermalProfile boost_prof = ThermalProfile::Performance;
    if (ParseThermalProfile(sec.GetStr(L"GameBoostProfile", L"performance"), boost_prof) &&
        (boost_prof == ThermalProfile::Performance || boost_prof == ThermalProfile::Unleashed)) {
        out.automation.game_boost_profile = boost_prof;
    }
    const wchar_t* exes = sec.GetStr(L"GameBoostExes", L"");
    if (exes && exes[0] != L'\0') {
        out.automation.game_boost_exes = exes;
    }

    // [VitalsHud]
    sec.Load(path, L"VitalsHud");
    out.vitals_hud_enabled = sec.GetInt(L"Enabled", 0) != 0;
    out.vitals_hud_corner = static_cast<uint8_t>(std::clamp<UINT>(sec.GetInt(L"Corner", 1), 0u, 3u));

    // [BiosPower]
    sec.Load(path, L"BiosPower");
    out.bios_power.pl1_watts = static_cast<uint16_t>(std::clamp<UINT>(sec.GetInt(L"Pl1Watts", 65), 15u, 200u));
    out.bios_power.pl2_watts = static_cast<uint16_t>(std::clamp<UINT>(sec.GetInt(L"Pl2Watts", 95), 25u, 240u));
    out.bios_power.pl4_watts = static_cast<uint16_t>(std::clamp<UINT>(sec.GetInt(L"Pl4Watts", 140), 60u, 300u));
    out.bios_power.icc_max_amps = static_cast<uint16_t>(std::clamp<UINT>(sec.GetInt(L"IccMaxAmps", 140), 60u, 240u));
    out.load_line_level = static_cast<uint8_t>(std::clamp<UINT>(sec.GetInt(L"LoadLineLevel", 0), 0u, 15u));

    // [AdaptivePower]
    sec.Load(path, L"AdaptivePower");
    out.adaptive_power.enabled = sec.GetInt(L"Enabled", 1) != 0;
    out.adaptive_power.unleashed_surface_temp_c =
        static_cast<uint8_t>(std::clamp<UINT>(sec.GetInt(L"UnleashedSurfaceTempC", 54), 42u, 54u));
    out.adaptive_power.max_battery_drain_pct =
        static_cast<uint8_t>(std::clamp<UINT>(sec.GetInt(L"MaxBatteryDrainPct", 20), 10u, 40u));

    // [GpuTuning]
    sec.Load(path, L"GpuTuning");
    out.gpu_tuning.eco_fps_cap_enabled = sec.GetInt(L"EcoFpsCap", 0) != 0;
    out.gpu_tuning.eco_fps_cap_active = sec.GetInt(L"EcoFpsCapActive", 0) != 0;
    out.gpu_tuning.saved_pre_eco_fps = sec.GetInt(L"SavedPreEcoFps", 0);
    out.gpu_tuning.core_offset_mhz = std::clamp<int>(static_cast<int>(sec.GetInt(L"CoreOffsetMhz", 0)), -250, 250);
    out.gpu_tuning.mem_offset_mhz = std::clamp<int>(static_cast<int>(sec.GetInt(L"MemOffsetMhz", 0)), -500, 1000);

    // [CleanCreek]
    sec.Load(path, L"CleanCreek");
    out.clean_creek_dirty = sec.GetInt(L"Active", 0) != 0;
    return true;
}

bool SaveAppConfig(const AppConfig& cfg) {
    std::wstring path = GetConfigFilePath();
    IniSectionWriter w;

    // [Lighting]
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
    w.AddStr(L"Effect", eff_key);
    w.AddInt(L"Speed", cfg.rgb_speed);
    w.AddInt(L"Reverse", cfg.rgb_reverse ? 1 : 0);
    w.AddInt(L"BacklightOn", cfg.backlight_on ? 1 : 0);
    w.AddInt(L"Brightness", cfg.backlight_brightness);
    w.AddInt(L"IdleAutoOff", cfg.backlight_idle_off ? 1 : 0);
    const wchar_t* keys[4] = {L"Zone0", L"Zone1", L"Zone2", L"Zone3"};
    for (int i = 0; i < 4; ++i) {
        w.AddStr(keys[i], FormatHexColor(cfg.zone_colors.zones[i]).c_str());
    }
    w.Flush(path, L"Lighting");

    // [Performance]
    w.AddStr(L"Profile", ThermalProfileName(cfg.thermal_profile));
    w.AddInt(L"SyncWinPower", cfg.sync_win_power ? 1 : 0);
    w.Flush(path, L"Performance");

    // [General]
    w.AddInt(L"CloseToTray", cfg.close_to_tray ? 1 : 0);
    w.AddInt(L"StartMinimized", cfg.start_minimized ? 1 : 0);
    w.AddInt(L"TranslucentUI", cfg.translucent_ui ? 1 : 0);
    w.Flush(path, L"General");

    // [FanCurve]
    w.AddInt(L"Enabled", cfg.fan_curve_enabled ? 1 : 0);
    w.AddStr(L"Points", FormatFanCurve(cfg.fan_curve_points).c_str());
    w.Flush(path, L"FanCurve");

    // [Automation]
    w.AddInt(L"AutoHzOnBattery", cfg.automation.auto_hz_on_battery ? 1 : 0);
    w.AddInt(L"AcRefreshHz", static_cast<int>(cfg.automation.ac_refresh_hz));
    w.AddInt(L"BatteryRefreshHz", static_cast<int>(cfg.automation.battery_refresh_hz));
    w.AddInt(L"AutoEcoOnBattery", cfg.automation.auto_eco_on_battery ? 1 : 0);
    w.AddInt(L"GameBoostEnabled", cfg.automation.game_boost_enabled ? 1 : 0);
    w.AddStr(L"GameBoostProfile", ThermalProfileName(cfg.automation.game_boost_profile));
    w.AddStr(L"GameBoostExes", cfg.automation.game_boost_exes.c_str());
    w.Flush(path, L"Automation");

    // [VitalsHud]
    w.AddInt(L"Enabled", cfg.vitals_hud_enabled ? 1 : 0);
    w.AddInt(L"Corner", cfg.vitals_hud_corner);
    w.Flush(path, L"VitalsHud");

    // [BiosPower]
    w.AddInt(L"Pl1Watts", cfg.bios_power.pl1_watts);
    w.AddInt(L"Pl2Watts", cfg.bios_power.pl2_watts);
    w.AddInt(L"Pl4Watts", cfg.bios_power.pl4_watts);
    w.AddInt(L"IccMaxAmps", cfg.bios_power.icc_max_amps);
    w.AddInt(L"LoadLineLevel", cfg.load_line_level);
    w.Flush(path, L"BiosPower");

    // [AdaptivePower]
    w.AddInt(L"Enabled", cfg.adaptive_power.enabled ? 1 : 0);
    w.AddInt(L"UnleashedSurfaceTempC", cfg.adaptive_power.unleashed_surface_temp_c);
    w.AddInt(L"MaxBatteryDrainPct", cfg.adaptive_power.max_battery_drain_pct);
    w.Flush(path, L"AdaptivePower");

    // [GpuTuning]
    w.AddInt(L"EcoFpsCap", cfg.gpu_tuning.eco_fps_cap_enabled ? 1 : 0);
    w.AddInt(L"EcoFpsCapActive", cfg.gpu_tuning.eco_fps_cap_active ? 1 : 0);
    w.AddInt(L"SavedPreEcoFps", static_cast<int>(cfg.gpu_tuning.saved_pre_eco_fps));
    w.AddInt(L"CoreOffsetMhz", cfg.gpu_tuning.core_offset_mhz);
    w.AddInt(L"MemOffsetMhz", cfg.gpu_tuning.mem_offset_mhz);
    w.Flush(path, L"GpuTuning");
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
