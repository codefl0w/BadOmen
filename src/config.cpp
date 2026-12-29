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
    return true;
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
