#include "monitor_ddc.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <physicalmonitorenumerationapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <cwctype>

namespace badomen {

namespace {

std::wstring ToLowerTrim(std::wstring s) {
    while (!s.empty() && std::iswspace(s.front())) s.erase(s.begin());
    while (!s.empty() && std::iswspace(s.back())) s.pop_back();
    for (wchar_t& ch : s) ch = static_cast<wchar_t>(std::towlower(ch));
    return s;
}

// Dynamically loaded dxva2.dll function table (thread-safe Meyers singleton; avoids
// static dependency when unused and avoids unsafe FreeLibrary during process shutdown).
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

    Dxva2Api() {
        dll = LoadLibraryExW(L"dxva2.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!dll) return;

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
        }
    }

    bool Ready() const { return dll != nullptr; }
};

const Dxva2Api& GetDxva2() {
    static const Dxva2Api api;
    return api;
}

struct DdcBrightnessProbe {
    bool ok = false;
    bool via_high_level = false;
    DWORD min_val = 0;
    DWORD cur_val = 0;
    DWORD max_val = 0;
};

uint32_t ComputePercentClamped(DWORD cur, DWORD mn, DWORD mx) {
    if (mx <= mn) return 0;
    DWORD clamped = std::clamp(cur, mn, mx);
    double pct = 100.0 * static_cast<double>(clamped - mn) / static_cast<double>(mx - mn);
    return static_cast<uint32_t>(std::clamp<long>(std::lround(pct), 0L, 100L));
}

// Single authoritative DDC/CI probe shared by EnumerateExternalMonitors and WithExternalMonitorHandle
// so external monitor indices always match 1-to-1.
DdcBrightnessProbe ProbeDdcBrightness(const Dxva2Api& api, HANDLE h) {
    DdcBrightnessProbe p{};
    DWORD mn = 0, cur = 0, mx = 0;
    if (api.get_bright && api.get_bright(h, &mn, &cur, &mx) && mx > mn) {
        p.ok = true;
        p.via_high_level = true;
        p.min_val = mn;
        p.cur_val = cur;
        p.max_val = mx;
        return p;
    }
    if (api.get_vcp(h, vcp::kBrightness, nullptr, &cur, &mx) && mx > 0) {
        p.ok = true;
        p.via_high_level = false;
        p.min_val = 0;
        p.cur_val = cur;
        p.max_val = mx;
        return p;
    }
    return p;
}

// MCCS mandates 40-50ms bus turnaround between DDC/CI commands; retry once after 40ms on transient NAK.
template <typename WriteFn>
bool WriteDdcWithRetry(WriteFn&& fn) {
    if (fn()) return true;
    Sleep(40);
    return fn();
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

// Helper: locates the Nth DDC/CI-capable physical monitor and executes an action on its handle.
template <typename Fn>
bool WithExternalMonitorHandle(uint32_t target_idx, std::wstring& err, Fn&& fn) {
    const auto& api = GetDxva2();
    if (!api.Ready()) {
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
            DdcBrightnessProbe probe = ProbeDdcBrightness(api, h);
            if (!probe.ok) continue;

            if (ddc_idx == target_idx) {
                ok = fn(api, h, probe, err);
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
    if (s == L"vga" || s == L"vga1") { out_vcp_code = 0x01; return true; }
    if (s == L"dvi" || s == L"dvi1") { out_vcp_code = 0x03; return true; }
    if (s == L"dp" || s == L"dp1" || s == L"displayport" || s == L"displayport1") { out_vcp_code = 0x0F; return true; }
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
    const auto& api = GetDxva2();
    if (!api.Ready()) return result;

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
            DdcBrightnessProbe bprobe = ProbeDdcBrightness(api, h);

            // Internal laptop panels reject DDC/CI brightness reads; skip non-DDC displays.
            if (!bprobe.ok) continue;

            ExternalMonitorInfo info{};
            info.device_name = entry.device_name;
            info.width = entry.width;
            info.height = entry.height;
            info.refresh_hz = entry.refresh_hz;
            info.is_primary = entry.is_primary;

            size_t desc_len = wcsnlen(phys[i].szPhysicalMonitorDescription, PHYSICAL_MONITOR_DESCRIPTION_SIZE);
            std::wstring desc(phys[i].szPhysicalMonitorDescription, desc_len);
            if (!entry.friendly_name.empty() &&
                entry.friendly_name != L"Generic PnP Monitor" &&
                entry.friendly_name != L"Generic Monitor") {
                info.description = entry.friendly_name;
            } else if (!desc.empty()) {
                info.description = desc;
            } else {
                info.description = entry.device_name;
            }

            info.has_brightness = true;
            info.brightness = ComputePercentClamped(bprobe.cur_val, bprobe.min_val, bprobe.max_val);
            info.brightness_max = 100;

            DWORD c_min = 0, c_cur = 0, c_max = 0;
            if (api.get_contrast && api.get_contrast(h, &c_min, &c_cur, &c_max) && c_max > c_min) {
                info.has_contrast = true;
                info.contrast = ComputePercentClamped(c_cur, c_min, c_max);
                info.contrast_max = 100;
            } else if (api.get_vcp(h, vcp::kContrast, nullptr, &c_cur, &c_max) && c_max > 0) {
                info.has_contrast = true;
                info.contrast = ComputePercentClamped(c_cur, 0, c_max);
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
    return WithExternalMonitorHandle(monitor_index, err, [&](const Dxva2Api& api, HANDLE h, const DdcBrightnessProbe& probe, std::wstring& e) {
        if (probe.via_high_level && api.set_bright && probe.max_val > probe.min_val) {
            DWORD val = probe.min_val + static_cast<DWORD>(std::lround(
                static_cast<double>(pct) / 100.0 * static_cast<double>(probe.max_val - probe.min_val)));
            if (WriteDdcWithRetry([&] { return api.set_bright(h, val) != FALSE; })) return true;
        }
        DWORD vcp_max = (probe.max_val > 0 && !probe.via_high_level) ? probe.max_val : 100u;
        if (probe.via_high_level) {
            DWORD vc = 0, vm = 0;
            if (api.get_vcp(h, vcp::kBrightness, nullptr, &vc, &vm) && vm > 0) vcp_max = vm;
        }
        DWORD scaled = static_cast<DWORD>(std::lround(static_cast<double>(pct) / 100.0 * static_cast<double>(vcp_max)));
        if (WriteDdcWithRetry([&] { return api.set_vcp(h, vcp::kBrightness, scaled) != FALSE; })) return true;
        e = L"Monitor rejected DDC/CI brightness write.";
        return false;
    });
}

bool SetExternalMonitorContrast(uint32_t monitor_index, uint32_t percent, std::wstring& err) {
    uint32_t pct = std::min<uint32_t>(percent, 100);
    return WithExternalMonitorHandle(monitor_index, err, [&](const Dxva2Api& api, HANDLE h, const DdcBrightnessProbe&, std::wstring& e) {
        DWORD mn = 0, cur = 0, mx = 0;
        if (api.get_contrast && api.set_contrast && api.get_contrast(h, &mn, &cur, &mx) && mx > mn) {
            DWORD val = mn + static_cast<DWORD>(std::lround(static_cast<double>(pct) / 100.0 * static_cast<double>(mx - mn)));
            if (WriteDdcWithRetry([&] { return api.set_contrast(h, val) != FALSE; })) return true;
        }
        DWORD vcp_max = 100;
        DWORD vc = 0, vm = 0;
        if (api.get_vcp(h, vcp::kContrast, nullptr, &vc, &vm) && vm > 0) vcp_max = vm;
        DWORD scaled = static_cast<DWORD>(std::lround(static_cast<double>(pct) / 100.0 * static_cast<double>(vcp_max)));
        if (WriteDdcWithRetry([&] { return api.set_vcp(h, vcp::kContrast, scaled) != FALSE; })) return true;
        e = L"Monitor rejected DDC/CI contrast write.";
        return false;
    });
}

bool SetExternalMonitorVcp(uint32_t monitor_index, uint8_t vcp_code, uint32_t value, std::wstring& err) {
    return WithExternalMonitorHandle(monitor_index, err, [&](const Dxva2Api& api, HANDLE h, const DdcBrightnessProbe&, std::wstring& e) {
        if (WriteDdcWithRetry([&] { return api.set_vcp(h, vcp_code, value) != FALSE; })) return true;
        wchar_t hex[16]{};
        swprintf_s(hex, L"0x%02X", static_cast<unsigned>(vcp_code));
        e = L"Monitor rejected DDC/CI VCP write (code " + std::wstring(hex) + L").";
        return false;
    });
}

}  // namespace badomen
