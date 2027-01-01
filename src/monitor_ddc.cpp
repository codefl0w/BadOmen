#include "monitor_ddc.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <physicalmonitorenumerationapi.h>

#include <algorithm>
#include <cmath>
#include <cwctype>

namespace badomen {

namespace {

std::wstring ToLowerTrim(std::wstring s) {
    while (!s.empty() && std::iswspace(s.front())) s.erase(s.begin());
    while (!s.empty() && std::iswspace(s.back())) s.pop_back();
    for (wchar_t& ch : s) ch = static_cast<wchar_t>(std::towlower(ch));
    return s;
}

// Dynamically loaded dxva2.dll function table (avoids static dependency when unused).
struct Dxva2Api {
    using FnGetNum = BOOL(WINAPI*)(HMONITOR, LPDWORD);
    using FnGetPhys = BOOL(WINAPI*)(HMONITOR, DWORD, LPPHYSICAL_MONITOR);
    using FnDestroyPhys = BOOL(WINAPI*)(DWORD, LPPHYSICAL_MONITOR);
    using FnGetVcp = BOOL(WINAPI*)(HANDLE, BYTE, DWORD*, LPDWORD, LPDWORD);
    using FnSetVcp = BOOL(WINAPI*)(HANDLE, BYTE, DWORD);
    using FnGetBright = BOOL(WINAPI*)(HANDLE, LPDWORD, LPDWORD, LPDWORD);
    using FnSetBright = BOOL(WINAPI*)(HANDLE, DWORD);
    using FnGetContrast = BOOL(WINAPI*)(HANDLE, LPDWORD, LPDWORD, LPDWORD);
    using FnSetContrast = BOOL(WINAPI*)(HANDLE, DWORD);

    HMODULE dll = nullptr;
    FnGetNum get_num = nullptr;
    FnGetPhys get_phys = nullptr;
    FnDestroyPhys destroy_phys = nullptr;
    FnGetVcp get_vcp = nullptr;
    FnSetVcp set_vcp = nullptr;
    FnGetBright get_bright = nullptr;
    FnSetBright set_bright = nullptr;
    FnGetContrast get_contrast = nullptr;
    FnSetContrast set_contrast = nullptr;
    bool loaded = false;

    ~Dxva2Api() {
        if (dll) {
            FreeLibrary(dll);
            dll = nullptr;
        }
    }

    bool EnsureLoaded() {
        if (loaded) return dll != nullptr;
        loaded = true;
        dll = LoadLibraryW(L"dxva2.dll");
        if (!dll) return false;

        get_num = reinterpret_cast<FnGetNum>(GetProcAddress(dll, "GetNumberOfPhysicalMonitorsFromHMONITOR"));
        get_phys = reinterpret_cast<FnGetPhys>(GetProcAddress(dll, "GetPhysicalMonitorsFromHMONITOR"));
        destroy_phys = reinterpret_cast<FnDestroyPhys>(GetProcAddress(dll, "DestroyPhysicalMonitors"));
        get_vcp = reinterpret_cast<FnGetVcp>(GetProcAddress(dll, "GetVCPFeatureAndVCPFeatureReply"));
        set_vcp = reinterpret_cast<FnSetVcp>(GetProcAddress(dll, "SetVCPFeature"));
        get_bright = reinterpret_cast<FnGetBright>(GetProcAddress(dll, "GetMonitorBrightness"));
        set_bright = reinterpret_cast<FnSetBright>(GetProcAddress(dll, "SetMonitorBrightness"));
        get_contrast = reinterpret_cast<FnGetContrast>(GetProcAddress(dll, "GetMonitorContrast"));
        set_contrast = reinterpret_cast<FnSetContrast>(GetProcAddress(dll, "SetMonitorContrast"));

        if (!get_num || !get_phys || !destroy_phys || !get_vcp || !set_vcp) {
            FreeLibrary(dll);
            dll = nullptr;
            return false;
        }
        return true;
    }
};

Dxva2Api& GetDxva2() {
    static Dxva2Api api;
    return api;
}

struct EnumMonitorEntry {
    HMONITOR hmon = nullptr;
    std::wstring device_name;
    std::wstring friendly_name;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t refresh_hz = 0;
    bool is_primary = false;
};

std::wstring QueryFriendlyMonitorName(const wchar_t* gdi_device) {
    DISPLAY_DEVICEW dd{};
    dd.cb = sizeof(dd);
    if (EnumDisplayDevicesW(gdi_device, 0, &dd, 0) && dd.DeviceString[0] != L'\0') {
        return dd.DeviceString;
    }
    return L"";
}

BOOL CALLBACK MonitorEnumCb(HMONITOR hmon, HDC, LPRECT, LPARAM lp) {
    auto* list = reinterpret_cast<std::vector<EnumMonitorEntry>*>(lp);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hmon, &mi)) return TRUE;

    EnumMonitorEntry e{};
    e.hmon = hmon;
    e.device_name = mi.szDevice;
    e.friendly_name = QueryFriendlyMonitorName(mi.szDevice);
    e.is_primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;

    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsExW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm, 0)) {
        e.width = dm.dmPelsWidth;
        e.height = dm.dmPelsHeight;
        e.refresh_hz = dm.dmDisplayFrequency;
    }
    list->push_back(std::move(e));
    return TRUE;
}

struct ProbedBrightnessRange {
    bool has_range = false;
    DWORD min_val = 0;
    DWORD max_val = 0;
};

// Helper: locates the Nth DDC/CI-capable physical monitor and executes an action on its handle.
template <typename Fn>
bool WithExternalMonitorHandle(uint32_t target_idx, std::wstring& err, Fn&& fn) {
    auto& api = GetDxva2();
    if (!api.EnsureLoaded()) {
        err = L"dxva2.dll is unavailable on this system.";
        return false;
    }

    std::vector<EnumMonitorEntry> hmons;
    EnumDisplayMonitors(nullptr, nullptr, MonitorEnumCb, reinterpret_cast<LPARAM>(&hmons));

    uint32_t ddc_idx = 0;
    for (const auto& entry : hmons) {
        DWORD count = 0;
        if (!api.get_num(entry.hmon, &count) || count == 0) continue;
        std::vector<PHYSICAL_MONITOR> phys(count);
        if (!api.get_phys(entry.hmon, count, phys.data())) continue;

        bool done = false;
        bool ok = false;
        for (DWORD i = 0; i < count; ++i) {
            HANDLE h = phys[i].hPhysicalMonitor;
            DWORD v_cur = 0, v_max = 0, v_min = 0;
            bool responds = false;
            ProbedBrightnessRange br{};
            if (api.get_bright && api.get_bright(h, &v_min, &v_cur, &v_max)) {
                responds = true;
                if (v_max > v_min) {
                    br.has_range = true;
                    br.min_val = v_min;
                    br.max_val = v_max;
                }
            } else if (api.get_vcp(h, vcp::kBrightness, nullptr, &v_cur, &v_max)) {
                responds = true;
            }
            if (!responds) continue;

            if (ddc_idx == target_idx) {
                ok = fn(api, h, br, err);
                done = true;
                break;
            }
            ++ddc_idx;
        }
        api.destroy_phys(count, phys.data());
        if (done) return ok;
    }

    err = L"External monitor #" + std::to_wstring(target_idx) + L" not found or does not respond to DDC/CI.";
    return false;
}

}  // namespace

const wchar_t* MonitorInputName(uint8_t vcp_code) {
    switch (vcp_code) {
        case 0x01: return L"VGA 1";
        case 0x03: return L"DVI 1";
        case 0x0F: return L"DisplayPort 1";
        case 0x10: return L"DisplayPort 2";
        case 0x11: return L"HDMI 1";
        case 0x12: return L"HDMI 2";
        case 0x1B: return L"USB-C";
        default:   return L"Other";
    }
}

bool ParseMonitorInput(const std::wstring& text, uint8_t& out_vcp_code) {
    std::wstring s = ToLowerTrim(text);
    if (s == L"dp" || s == L"dp1" || s == L"displayport1") { out_vcp_code = 0x0F; return true; }
    if (s == L"dp2" || s == L"displayport2") { out_vcp_code = 0x10; return true; }
    if (s == L"hdmi" || s == L"hdmi1") { out_vcp_code = 0x11; return true; }
    if (s == L"hdmi2") { out_vcp_code = 0x12; return true; }
    if (s == L"usbc" || s == L"usb-c" || s == L"typec") { out_vcp_code = 0x1B; return true; }
    return false;
}

const wchar_t* MonitorColorPresetName(uint8_t vcp_code) {
    switch (vcp_code) {
        case 0x01: return L"sRGB";
        case 0x04: return L"5000K";
        case 0x05: return L"Warm (6500K)";
        case 0x06: return L"Neutral (7500K)";
        case 0x08: return L"Cool (9300K)";
        case 0x0B: return L"User";
        default:   return L"Custom";
    }
}

bool ParseMonitorColorPreset(const std::wstring& text, uint8_t& out_vcp_code) {
    std::wstring s = ToLowerTrim(text);
    if (s == L"srgb") { out_vcp_code = 0x01; return true; }
    if (s == L"warm" || s == L"6500k") { out_vcp_code = 0x05; return true; }
    if (s == L"neutral" || s == L"7500k") { out_vcp_code = 0x06; return true; }
    if (s == L"cool" || s == L"9300k") { out_vcp_code = 0x08; return true; }
    if (s == L"user" || s == L"custom") { out_vcp_code = 0x0B; return true; }
    return false;
}

std::vector<ExternalMonitorInfo> EnumerateExternalMonitors() {
    std::vector<ExternalMonitorInfo> result;
    auto& api = GetDxva2();
    if (!api.EnsureLoaded()) return result;

    std::vector<EnumMonitorEntry> hmons;
    EnumDisplayMonitors(nullptr, nullptr, MonitorEnumCb, reinterpret_cast<LPARAM>(&hmons));

    uint32_t ddc_idx = 0;
    for (const auto& entry : hmons) {
        DWORD count = 0;
        if (!api.get_num(entry.hmon, &count) || count == 0) continue;
        std::vector<PHYSICAL_MONITOR> phys(count);
        if (!api.get_phys(entry.hmon, count, phys.data())) continue;

        for (DWORD i = 0; i < count; ++i) {
            HANDLE h = phys[i].hPhysicalMonitor;
            ExternalMonitorInfo info{};
            info.device_name = entry.device_name;
            info.width = entry.width;
            info.height = entry.height;
            info.refresh_hz = entry.refresh_hz;
            info.is_primary = entry.is_primary;

            std::wstring desc = phys[i].szPhysicalMonitorDescription;
            if (!entry.friendly_name.empty() &&
                entry.friendly_name != L"Generic PnP Monitor" &&
                entry.friendly_name != L"Generic Monitor") {
                info.description = entry.friendly_name;
            } else if (!desc.empty()) {
                info.description = desc;
            } else {
                info.description = entry.device_name;
            }

            DWORD b_min = 0, b_cur = 0, b_max = 0;
            if (api.get_bright && api.get_bright(h, &b_min, &b_cur, &b_max) && b_max > b_min) {
                info.has_brightness = true;
                info.brightness = static_cast<uint32_t>(
                    std::lround(100.0 * static_cast<double>(b_cur - b_min) / static_cast<double>(b_max - b_min)));
                info.brightness_max = 100;
            } else if (api.get_vcp(h, vcp::kBrightness, nullptr, &b_cur, &b_max) && b_max > 0) {
                info.has_brightness = true;
                info.brightness = static_cast<uint32_t>(
                    std::lround(100.0 * static_cast<double>(b_cur) / static_cast<double>(b_max)));
                info.brightness_max = 100;
            }

            // Internal laptop panels reject DDC/CI brightness reads; skip non-DDC displays.
            if (!info.has_brightness) continue;

            DWORD c_min = 0, c_cur = 0, c_max = 0;
            if (api.get_contrast && api.get_contrast(h, &c_min, &c_cur, &c_max) && c_max > c_min) {
                info.has_contrast = true;
                info.contrast = static_cast<uint32_t>(
                    std::lround(100.0 * static_cast<double>(c_cur - c_min) / static_cast<double>(c_max - c_min)));
                info.contrast_max = 100;
            } else if (api.get_vcp(h, vcp::kContrast, nullptr, &c_cur, &c_max) && c_max > 0) {
                info.has_contrast = true;
                info.contrast = static_cast<uint32_t>(
                    std::lround(100.0 * static_cast<double>(c_cur) / static_cast<double>(c_max)));
                info.contrast_max = 100;
            }

            DWORD in_cur = 0, in_max = 0;
            if (api.get_vcp(h, vcp::kInputSource, nullptr, &in_cur, &in_max)) {
                info.has_input = true;
                info.input_code = static_cast<uint8_t>(in_cur & 0xFFu);
            }

            DWORD pr_cur = 0, pr_max = 0;
            if (api.get_vcp(h, vcp::kColorPreset, nullptr, &pr_cur, &pr_max)) {
                info.has_preset = true;
                info.preset_code = static_cast<uint8_t>(pr_cur & 0xFFu);
            }

            info.index = ddc_idx++;
            result.push_back(std::move(info));
        }

        api.destroy_phys(count, phys.data());
    }
    return result;
}

bool SetExternalMonitorBrightness(uint32_t monitor_index, uint32_t percent, std::wstring& err) {
    uint32_t pct = std::min<uint32_t>(percent, 100);
    return WithExternalMonitorHandle(
        monitor_index, err, [&](Dxva2Api& api, HANDLE h, const ProbedBrightnessRange& br, std::wstring& e) {
            if (br.has_range && api.set_bright) {
                DWORD val = br.min_val + static_cast<DWORD>(
                    std::lround(static_cast<double>(pct) / 100.0 * static_cast<double>(br.max_val - br.min_val)));
                if (api.set_bright(h, val)) return true;
            }
            if (api.set_vcp(h, vcp::kBrightness, pct)) return true;
            e = L"Monitor rejected DDC/CI brightness write.";
            return false;
        });
}

bool SetExternalMonitorContrast(uint32_t monitor_index, uint32_t percent, std::wstring& err) {
    uint32_t pct = std::min<uint32_t>(percent, 100);
    return WithExternalMonitorHandle(
        monitor_index, err, [&](Dxva2Api& api, HANDLE h, const ProbedBrightnessRange&, std::wstring& e) {
            DWORD mn = 0, cur = 0, mx = 0;
            if (api.get_contrast && api.set_contrast && api.get_contrast(h, &mn, &cur, &mx) && mx > mn) {
                DWORD val = mn + static_cast<DWORD>(std::lround(static_cast<double>(pct) / 100.0 * static_cast<double>(mx - mn)));
                if (api.set_contrast(h, val)) return true;
            }
            if (api.set_vcp(h, vcp::kContrast, pct)) return true;
            e = L"Monitor rejected DDC/CI contrast write.";
            return false;
        });
}

bool SetExternalMonitorVcp(uint32_t monitor_index, uint8_t vcp_code, uint32_t value, std::wstring& err) {
    return WithExternalMonitorHandle(
        monitor_index, err, [&](Dxva2Api& api, HANDLE h, const ProbedBrightnessRange&, std::wstring& e) {
            if (api.set_vcp(h, vcp_code, value)) return true;
            e = L"Monitor rejected DDC/CI VCP write (code 0x" + std::to_wstring(vcp_code) + L").";
            return false;
        });
}

}  // namespace badomen
