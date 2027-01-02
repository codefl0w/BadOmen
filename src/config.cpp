// Within a thousand blurry memories, yours are the only thing that shines bright
// Your eyes will forever be my guide and compass
// And your voice forever my lullaby
// What takes me home

#include "config.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <oleauto.h>
#include <shlobj.h>
#include <taskschd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <mutex>
#include <utility>
#include <vector>

#pragma comment(lib, "taskschd.lib")

namespace badomen {

namespace {

constexpr const wchar_t* kTaskName = L"BadOmenTray";

// ============================================================================
// Thread-safe & cross-process-safe atomic UTF-16 LE INI Engine
// ============================================================================

struct ConfigLockGuard {
    std::unique_lock<std::mutex> local_lk;
    HANDLE named_mtx = nullptr;
    bool named_owned = false;

    ConfigLockGuard() : local_lk(LocalMutex()) {
        named_mtx = NamedMutex();
        if (named_mtx) {
            DWORD wr = WaitForSingleObject(named_mtx, 2000);
            if (wr == WAIT_OBJECT_0 || wr == WAIT_ABANDONED) {
                named_owned = true;
            }
        }
    }

    ~ConfigLockGuard() {
        if (named_owned && named_mtx) {
            ReleaseMutex(named_mtx);
        }
    }

    ConfigLockGuard(const ConfigLockGuard&) = delete;
    ConfigLockGuard& operator=(const ConfigLockGuard&) = delete;

    static std::mutex& LocalMutex() {
        static std::mutex mtx;
        return mtx;
    }

    static HANDLE NamedMutex() {
        static HANDLE h = CreateMutexW(nullptr, FALSE, L"Local\\BadOmenConfigLock");
        return h;
    }
};

std::wstring TrimWs(std::wstring s) {
    while (!s.empty() && std::iswspace(s.front())) s.erase(s.begin());
    while (!s.empty() && std::iswspace(s.back())) s.pop_back();
    return s;
}

struct IniSection {
    std::wstring name;
    std::vector<std::pair<std::wstring, std::wstring>> entries;
};

struct IniDoc {
    std::vector<IniSection> sections;

    IniSection* FindSection(const wchar_t* sec) {
        for (auto& s : sections) {
            if (_wcsicmp(s.name.c_str(), sec) == 0) return &s;
        }
        return nullptr;
    }

    const IniSection* FindSection(const wchar_t* sec) const {
        for (const auto& s : sections) {
            if (_wcsicmp(s.name.c_str(), sec) == 0) return &s;
        }
        return nullptr;
    }

    bool HasKey(const wchar_t* sec, const wchar_t* key) const {
        const IniSection* s = FindSection(sec);
        if (!s) return false;
        for (const auto& kv : s->entries) {
            if (_wcsicmp(kv.first.c_str(), key) == 0) return true;
        }
        return false;
    }

    std::wstring Get(const wchar_t* sec, const wchar_t* key, const wchar_t* def_val) const {
        const IniSection* s = FindSection(sec);
        if (!s) return def_val ? def_val : L"";
        for (const auto& kv : s->entries) {
            if (_wcsicmp(kv.first.c_str(), key) == 0) return kv.second;
        }
        return def_val ? def_val : L"";
    }

    void Set(const wchar_t* sec, const wchar_t* key, const std::wstring& val) {
        IniSection* s = FindSection(sec);
        if (!s) {
            sections.push_back({sec, {}});
            s = &sections.back();
        }
        for (auto& kv : s->entries) {
            if (_wcsicmp(kv.first.c_str(), key) == 0) {
                kv.second = val;
                return;
            }
        }
        s->entries.emplace_back(key, val);
    }

    void Remove(const wchar_t* sec, const wchar_t* key) {
        IniSection* s = FindSection(sec);
        if (!s) return;
        s->entries.erase(
            std::remove_if(s->entries.begin(), s->entries.end(),
                           [&](const auto& kv) { return _wcsicmp(kv.first.c_str(), key) == 0; }),
            s->entries.end());
    }
};

bool LoadIniDoc(const std::wstring& path, IniDoc& out) {
    out.sections.clear();
    HANDLE hf = CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER fsz{};
    if (!GetFileSizeEx(hf, &fsz) || fsz.QuadPart < 0 || fsz.QuadPart > 4LL * 1024LL * 1024LL) {
        CloseHandle(hf);
        return false;
    }

    std::vector<uint8_t> raw(static_cast<size_t>(fsz.QuadPart));
    size_t total = 0;
    while (total < raw.size()) {
        DWORD chunk = 0;
        DWORD want = static_cast<DWORD>(std::min<size_t>(raw.size() - total, 65536u));
        if (!ReadFile(hf, raw.data() + total, want, &chunk, nullptr) || chunk == 0) break;
        total += chunk;
    }
    CloseHandle(hf);
    raw.resize(total);

    std::wstring content;
    if (raw.size() >= 2 && raw[0] == 0xFFu && raw[1] == 0xFEu) {
        // UTF-16 LE with BOM
        size_t chars = (raw.size() - 2) / sizeof(wchar_t);
        content.resize(chars);
        if (chars > 0) std::memcpy(content.data(), raw.data() + 2, chars * sizeof(wchar_t));
    } else if (raw.size() >= 3 && raw[0] == 0xEFu && raw[1] == 0xBBu && raw[2] == 0xBFu) {
        // UTF-8 with BOM
        int src_len = static_cast<int>(raw.size() - 3);
        if (src_len > 0) {
            int n = MultiByteToWideChar(CP_UTF8, 0, reinterpret_cast<const char*>(raw.data() + 3), src_len, nullptr, 0);
            if (n > 0) {
                content.resize(static_cast<size_t>(n));
                MultiByteToWideChar(CP_UTF8, 0, reinterpret_cast<const char*>(raw.data() + 3), src_len, content.data(), n);
            }
        }
    } else if (!raw.empty()) {
        // Legacy ANSI INI created by older WritePrivateProfileStringW
        int src_len = static_cast<int>(raw.size());
        int n = MultiByteToWideChar(CP_ACP, 0, reinterpret_cast<const char*>(raw.data()), src_len, nullptr, 0);
        if (n > 0) {
            content.resize(static_cast<size_t>(n));
            MultiByteToWideChar(CP_ACP, 0, reinterpret_cast<const char*>(raw.data()), src_len, content.data(), n);
        }
    }

    std::wstring cur_section;
    size_t pos = 0;
    while (pos < content.size()) {
        size_t nl = content.find(L'\n', pos);
        std::wstring line = (nl == std::wstring::npos)
                                ? content.substr(pos)
                                : content.substr(pos, nl - pos);
        pos = (nl == std::wstring::npos) ? content.size() : (nl + 1);
        if (!line.empty() && line.back() == L'\r') line.pop_back();

        std::wstring trimmed = TrimWs(line);
        if (trimmed.empty() || trimmed.front() == L';' || trimmed.front() == L'#') continue;

        if (trimmed.front() == L'[' && trimmed.back() == L']' && trimmed.size() >= 3) {
            cur_section = TrimWs(trimmed.substr(1, trimmed.size() - 2));
            continue;
        }
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos || cur_section.empty()) continue;

        std::wstring key = TrimWs(line.substr(0, eq));
        std::wstring val = line.substr(eq + 1);
        if (!key.empty()) {
            out.Set(cur_section.c_str(), key.c_str(), val);
        }
    }
    return true;
}

bool SaveIniDocAtomic(const std::wstring& path, const IniDoc& doc) {
    std::wstring text;
    text.reserve(2048);
    text.push_back(L'\xFEFF');  // UTF-16 LE BOM (native Win32 INI Unicode format)

    for (const auto& sec : doc.sections) {
        if (sec.entries.empty()) continue;
        text.push_back(L'[');
        text.append(sec.name);
        text.append(L"]\r\n");
        for (const auto& kv : sec.entries) {
            text.append(kv.first);
            text.push_back(L'=');
            text.append(kv.second);
            text.append(L"\r\n");
        }
        text.append(L"\r\n");
    }

    std::wstring tmp = path + L".tmp." + std::to_wstring(GetCurrentProcessId()) +
                       L"." + std::to_wstring(GetCurrentThreadId());
    HANDLE hf = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;

    const auto* bytes = reinterpret_cast<const uint8_t*>(text.data());
    size_t total_bytes = text.size() * sizeof(wchar_t);
    size_t written_total = 0;
    bool write_ok = true;
    while (written_total < total_bytes) {
        DWORD chunk = 0;
        DWORD want = static_cast<DWORD>(std::min<size_t>(total_bytes - written_total, 65536u));
        if (!WriteFile(hf, bytes + written_total, want, &chunk, nullptr) || chunk == 0) {
            write_ok = false;
            break;
        }
        written_total += chunk;
    }
    if (write_ok) FlushFileBuffers(hf);
    CloseHandle(hf);

    if (!write_ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }

    for (int attempt = 0; attempt < 3; ++attempt) {
        if (MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return true;
        }
        Sleep(15);
    }
    DeleteFileW(tmp.c_str());
    return false;
}

bool ParseIniInt(const std::wstring& s, int& out_val) {
    std::wstring t = TrimWs(s);
    if (t.empty()) return false;
    wchar_t* end = nullptr;
    errno = 0;
    long v = wcstol(t.c_str(), &end, 10);
    if (errno == ERANGE || !end || end == t.c_str() || *end != L'\0') return false;
    out_val = static_cast<int>(v);
    return true;
}

int ReadIniIntRaw(const IniDoc& doc, const wchar_t* sec, const wchar_t* key, int def_val) {
    if (!doc.HasKey(sec, key)) return def_val;
    int parsed = def_val;
    if (ParseIniInt(doc.Get(sec, key, L""), parsed)) return parsed;
    return def_val;
}

int ReadIniIntClamped(const IniDoc& doc, const wchar_t* sec, const wchar_t* key, int def_val, int min_v, int max_v) {
    return std::clamp(ReadIniIntRaw(doc, sec, key, def_val), min_v, max_v);
}

// ============================================================================
// Native Windows Task Scheduler 2.0 COM Helpers (zero schtasks.exe subprocesses)
// ============================================================================

struct ComAutoInit {
    bool ok = false;
    bool need_uninit = false;

    ComAutoInit() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(hr)) {
            ok = true;
            need_uninit = true;
        } else if (hr == RPC_E_CHANGED_MODE) {
            ok = true;
        }
    }

    ~ComAutoInit() {
        if (need_uninit) CoUninitialize();
    }

    ComAutoInit(const ComAutoInit&) = delete;
    ComAutoInit& operator=(const ComAutoInit&) = delete;
};

struct BstrGuard {
    BSTR b = nullptr;

    explicit BstrGuard(const wchar_t* s) : b(s ? SysAllocString(s) : nullptr) {}
    ~BstrGuard() {
        if (b) SysFreeString(b);
    }

    BstrGuard(const BstrGuard&) = delete;
    BstrGuard& operator=(const BstrGuard&) = delete;

    operator BSTR() const { return b; }
};

template <typename T>
struct ComPtr {
    T* ptr = nullptr;

    ComPtr() = default;
    ~ComPtr() { Reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    void Reset() {
        if (ptr) {
            ptr->Release();
            ptr = nullptr;
        }
    }

    T** Put() {
        Reset();
        return &ptr;
    }

    T* operator->() const { return ptr; }
    T* Get() const { return ptr; }
    explicit operator bool() const { return ptr != nullptr; }
};

HRESULT ConnectTaskSchedulerRoot(ComPtr<ITaskService>& out_svc, ComPtr<ITaskFolder>& out_root) {
    HRESULT hr = CoCreateInstance(
        CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER,
        IID_ITaskService, reinterpret_cast<void**>(out_svc.Put()));
    if (FAILED(hr) || !out_svc) return FAILED(hr) ? hr : E_FAIL;

    VARIANT empty;
    VariantInit(&empty);
    hr = out_svc->Connect(empty, empty, empty, empty);
    if (FAILED(hr)) return hr;

    BstrGuard root_path(L"\\");
    hr = out_svc->GetFolder(root_path, out_root.Put());
    return hr;
}

std::wstring ResolveConfigFilePathOnce() {
    wchar_t appdata[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appdata)) && appdata[0] != L'\0') {
        std::wstring dir = std::wstring(appdata) + L"\\BadOmen";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\config.ini";
    }
    // Never return a bare filename ("badomen.ini") because Win32 INI APIs resolve bare names to C:\Windows.
    wchar_t exe_buf[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        std::wstring exe_dir(exe_buf, len);
        size_t slash = exe_dir.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            return exe_dir.substr(0, slash + 1) + L"badomen.ini";
        }
    }
    return L".\\badomen.ini";
}

}  // namespace

std::wstring GetConfigFilePath() {
    static const std::wstring cached = ResolveConfigFilePathOnce();
    return cached;
}

bool LoadAppConfigFromPath(const std::wstring& path, AppConfig& out) {
    IniDoc doc;
    {
        ConfigLockGuard lock;
        if (!LoadIniDoc(path, doc)) return false;
    }

    RgbEffect eff = RgbEffect::Static;
    if (ParseRgbEffect(doc.Get(L"Lighting", L"Effect", L"static"), eff)) out.rgb_effect = eff;

    out.rgb_speed = static_cast<uint8_t>(ReadIniIntClamped(doc, L"Lighting", L"Speed", 50, 1, 100));
    out.rgb_reverse = ReadIniIntRaw(doc, L"Lighting", L"Reverse", 0) != 0;
    out.backlight_on = ReadIniIntRaw(doc, L"Lighting", L"BacklightOn", 1) != 0;
    out.backlight_brightness = static_cast<uint8_t>(ReadIniIntClamped(doc, L"Lighting", L"Brightness", 100, 0, 100));
    out.backlight_idle_off = ReadIniIntRaw(doc, L"Lighting", L"IdleAutoOff", 0) != 0;

    const wchar_t* keys[4] = {L"Zone0", L"Zone1", L"Zone2", L"Zone3"};
    for (int i = 0; i < 4; ++i) {
        RgbColor c{};
        if (ParseHexColor(doc.Get(L"Lighting", keys[i], L""), c)) out.zone_colors.zones[i] = c;
    }

    ThermalProfile prof = ThermalProfile::Balanced;
    if (ParseThermalProfile(doc.Get(L"Performance", L"Profile", L"balanced"), prof)) out.thermal_profile = prof;

    out.sync_win_power = ReadIniIntRaw(doc, L"Performance", L"SyncWinPower", 1) != 0;
    out.close_to_tray = ReadIniIntRaw(doc, L"General", L"CloseToTray", 1) != 0;
    out.start_minimized = ReadIniIntRaw(doc, L"General", L"StartMinimized", 0) != 0;
    out.translucent_ui = ReadIniIntRaw(doc, L"General", L"TranslucentUI", 1) != 0;

    // Custom fan curve (4 named profile slots + backwards-compatible Points migration)
    out.fan_curve_enabled = ReadIniIntRaw(doc, L"FanCurve", L"Enabled", 0) != 0;
    out.fan_curve_bank = GetDefaultFanCurveBank();
    out.fan_curve_bank.active_slot = static_cast<uint8_t>(
        ReadIniIntClamped(doc, L"FanCurve", L"ActiveSlot", 1, 0, static_cast<int>(kFanCurveProfileCount - 1)));
    bool any_slot_saved = false;
    for (size_t i = 0; i < kFanCurveProfileCount; ++i) {
        std::wstring k_name = L"Slot" + std::to_wstring(i) + L"Name";
        std::wstring k_pts = L"Slot" + std::to_wstring(i) + L"Points";
        if (doc.HasKey(L"FanCurve", k_name.c_str())) {
            std::wstring nm = doc.Get(L"FanCurve", k_name.c_str(), L"");
            if (!nm.empty()) {
                out.fan_curve_bank.slots[i].name =
                    SanitizeProfileName(nm, GetDefaultFanCurveSlot(i).name);
                any_slot_saved = true;
            }
        }
        if (doc.HasKey(L"FanCurve", k_pts.c_str())) {
            FanCurvePoints parsed{};
            if (ParseFanCurve(doc.Get(L"FanCurve", k_pts.c_str(), L""), parsed)) {
                out.fan_curve_bank.slots[i].points = parsed;
                any_slot_saved = true;
            }
        }
    }
    if (!any_slot_saved && doc.HasKey(L"FanCurve", L"Points")) {
        FanCurvePoints parsed_curve{};
        if (ParseFanCurve(doc.Get(L"FanCurve", L"Points", L""), parsed_curve)) {
            if (parsed_curve == GetFanCurvePreset(FanCurvePreset::Quiet)) {
                out.fan_curve_bank.active_slot = 0;
            } else if (parsed_curve == GetFanCurvePreset(FanCurvePreset::Balanced)) {
                out.fan_curve_bank.active_slot = 1;
            } else if (parsed_curve == GetFanCurvePreset(FanCurvePreset::Aggressive)) {
                out.fan_curve_bank.active_slot = 2;
            } else {
                out.fan_curve_bank.active_slot = 3;
                out.fan_curve_bank.slots[3].points = parsed_curve;
            }
        }
    }
    out.fan_curve_points = out.fan_curve_bank.Active().points;

    // Smart automation
    out.automation.auto_hz_on_battery = ReadIniIntRaw(doc, L"Automation", L"AutoHzOnBattery", 0) != 0;
    out.automation.ac_refresh_hz = static_cast<uint32_t>(ReadIniIntClamped(doc, L"Automation", L"AcRefreshHz", 0, 0, 1000));
    out.automation.battery_refresh_hz = static_cast<uint32_t>(ReadIniIntClamped(doc, L"Automation", L"BatteryRefreshHz", 0, 0, 1000));
    out.automation.auto_eco_on_battery = ReadIniIntRaw(doc, L"Automation", L"AutoEcoOnBattery", 0) != 0;
    out.automation.game_boost_enabled = ReadIniIntRaw(doc, L"Automation", L"GameBoostEnabled", 0) != 0;
    ThermalProfile boost_prof = ThermalProfile::Performance;
    if (ParseThermalProfile(doc.Get(L"Automation", L"GameBoostProfile", L"performance"), boost_prof) &&
        (boost_prof == ThermalProfile::Performance || boost_prof == ThermalProfile::Unleashed)) {
        out.automation.game_boost_profile = boost_prof;
    }
    if (doc.HasKey(L"Automation", L"GameBoostExes")) {
        out.automation.game_boost_exes = doc.Get(L"Automation", L"GameBoostExes", L"");
    }

    // Floating Vitals HUD
    out.vitals_hud_enabled = ReadIniIntRaw(doc, L"VitalsHud", L"Enabled", 0) != 0;
    out.vitals_hud_corner = static_cast<uint8_t>(ReadIniIntClamped(doc, L"VitalsHud", L"Corner", 1, 0, 3));

    // BIOS Unleashed CPU power sliders (signed parse before clamp so negative values never wrap to MAX)
    out.bios_power.pl1_watts = static_cast<uint16_t>(ReadIniIntClamped(doc, L"BiosPower", L"Pl1Watts", 65, 15, 200));
    out.bios_power.pl2_watts = static_cast<uint16_t>(ReadIniIntClamped(doc, L"BiosPower", L"Pl2Watts", 95, 25, 240));
    out.bios_power.pl4_watts = static_cast<uint16_t>(ReadIniIntClamped(doc, L"BiosPower", L"Pl4Watts", 140, 60, 300));
    out.bios_power.icc_max_amps = static_cast<uint16_t>(ReadIniIntClamped(doc, L"BiosPower", L"IccMaxAmps", 140, 60, 240));
    out.load_line_level = static_cast<uint8_t>(ReadIniIntClamped(doc, L"BiosPower", L"LoadLineLevel", 0, 0, 15));

    // Adaptive Power Governor
    out.adaptive_power.enabled = ReadIniIntRaw(doc, L"AdaptivePower", L"Enabled", 1) != 0;
    out.adaptive_power.unleashed_surface_temp_c = static_cast<uint8_t>(
        ReadIniIntClamped(doc, L"AdaptivePower", L"UnleashedSurfaceTempC", 54, 42, 54));
    out.adaptive_power.max_battery_drain_pct = static_cast<uint8_t>(
        ReadIniIntClamped(doc, L"AdaptivePower", L"MaxBatteryDrainPct", 20, 10, 40));

    // Driverless NVAPI GPU tuning & Eco 60 FPS cap
    out.gpu_tuning.eco_fps_cap_enabled = ReadIniIntRaw(doc, L"GpuTuning", L"EcoFpsCap", 0) != 0;
    out.gpu_tuning.eco_fps_cap_active = ReadIniIntRaw(doc, L"GpuTuning", L"EcoFpsCapActive", 0) != 0;
    out.gpu_tuning.saved_pre_eco_fps = static_cast<uint32_t>(
        ReadIniIntClamped(doc, L"GpuTuning", L"SavedPreEcoFps", 0, 0, 1000));
    out.gpu_tuning.core_offset_mhz = ReadIniIntClamped(doc, L"GpuTuning", L"CoreOffsetMhz", 0, -250, 250);
    out.gpu_tuning.mem_offset_mhz = ReadIniIntClamped(doc, L"GpuTuning", L"MemOffsetMhz", 0, -500, 1000);

    // Native System Optimizer
    out.optimizer_clean_mask = static_cast<uint32_t>(
        ReadIniIntClamped(doc, L"Optimizer", L"CleanMask", static_cast<int>(kDefaultCleanMask),
                          0, static_cast<int>(kAllCleanMask))) & kAllCleanMask;

    out.clean_creek_dirty = ReadIniIntRaw(doc, L"CleanCreek", L"Active", 0) != 0;
    return true;
}

bool LoadAppConfig(AppConfig& out) {
    return LoadAppConfigFromPath(GetConfigFilePath(), out);
}

bool SaveAppConfigToPath(const std::wstring& path, const AppConfig& cfg) {
    ConfigLockGuard lock;
    IniDoc doc;
    LoadIniDoc(path, doc);  // Preserves [OfficialHubBackup], [CleanCreek], and worker-owned EcoFps keys

    auto set_int = [&](const wchar_t* sec, const wchar_t* key, int val) {
        doc.Set(sec, key, std::to_wstring(val));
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
    doc.Set(L"Lighting", L"Effect", eff_key);
    set_int(L"Lighting", L"Speed", cfg.rgb_speed);
    set_int(L"Lighting", L"Reverse", cfg.rgb_reverse ? 1 : 0);
    set_int(L"Lighting", L"BacklightOn", cfg.backlight_on ? 1 : 0);
    set_int(L"Lighting", L"Brightness", cfg.backlight_brightness);
    set_int(L"Lighting", L"IdleAutoOff", cfg.backlight_idle_off ? 1 : 0);

    const wchar_t* keys[4] = {L"Zone0", L"Zone1", L"Zone2", L"Zone3"};
    for (int i = 0; i < 4; ++i) {
        doc.Set(L"Lighting", keys[i], FormatHexColor(cfg.zone_colors.zones[i]));
    }

    doc.Set(L"Performance", L"Profile", ThermalProfileName(cfg.thermal_profile));
    set_int(L"Performance", L"SyncWinPower", cfg.sync_win_power ? 1 : 0);
    set_int(L"General", L"CloseToTray", cfg.close_to_tray ? 1 : 0);
    set_int(L"General", L"StartMinimized", cfg.start_minimized ? 1 : 0);
    set_int(L"General", L"TranslucentUI", cfg.translucent_ui ? 1 : 0);

    // Custom fan curve (4 named profile slots + legacy Points mirror)
    set_int(L"FanCurve", L"Enabled", cfg.fan_curve_enabled ? 1 : 0);
    set_int(L"FanCurve", L"ActiveSlot", cfg.fan_curve_bank.active_slot);
    for (size_t i = 0; i < kFanCurveProfileCount; ++i) {
        std::wstring k_name = L"Slot" + std::to_wstring(i) + L"Name";
        std::wstring k_pts = L"Slot" + std::to_wstring(i) + L"Points";
        std::wstring nm = SanitizeProfileName(cfg.fan_curve_bank.slots[i].name, GetDefaultFanCurveSlot(i).name);
        doc.Set(L"FanCurve", k_name.c_str(), nm);
        doc.Set(L"FanCurve", k_pts.c_str(), FormatFanCurve(cfg.fan_curve_bank.slots[i].points));
    }
    doc.Set(L"FanCurve", L"Points", FormatFanCurve(cfg.fan_curve_points));

    // Smart automation
    set_int(L"Automation", L"AutoHzOnBattery", cfg.automation.auto_hz_on_battery ? 1 : 0);
    set_int(L"Automation", L"AcRefreshHz", static_cast<int>(cfg.automation.ac_refresh_hz));
    set_int(L"Automation", L"BatteryRefreshHz", static_cast<int>(cfg.automation.battery_refresh_hz));
    set_int(L"Automation", L"AutoEcoOnBattery", cfg.automation.auto_eco_on_battery ? 1 : 0);
    set_int(L"Automation", L"GameBoostEnabled", cfg.automation.game_boost_enabled ? 1 : 0);
    doc.Set(L"Automation", L"GameBoostProfile", ThermalProfileName(cfg.automation.game_boost_profile));
    doc.Set(L"Automation", L"GameBoostExes", cfg.automation.game_boost_exes);

    // Floating Vitals HUD
    set_int(L"VitalsHud", L"Enabled", cfg.vitals_hud_enabled ? 1 : 0);
    set_int(L"VitalsHud", L"Corner", cfg.vitals_hud_corner);

    // BIOS Unleashed CPU power sliders
    set_int(L"BiosPower", L"Pl1Watts", cfg.bios_power.pl1_watts);
    set_int(L"BiosPower", L"Pl2Watts", cfg.bios_power.pl2_watts);
    set_int(L"BiosPower", L"Pl4Watts", cfg.bios_power.pl4_watts);
    set_int(L"BiosPower", L"IccMaxAmps", cfg.bios_power.icc_max_amps);
    set_int(L"BiosPower", L"LoadLineLevel", cfg.load_line_level);

    // Adaptive Power Governor
    set_int(L"AdaptivePower", L"Enabled", cfg.adaptive_power.enabled ? 1 : 0);
    set_int(L"AdaptivePower", L"UnleashedSurfaceTempC", cfg.adaptive_power.unleashed_surface_temp_c);
    set_int(L"AdaptivePower", L"MaxBatteryDrainPct", cfg.adaptive_power.max_battery_drain_pct);

    // Driverless NVAPI GPU tuning (EcoFpsCapActive & SavedPreEcoFps are worker-owned via SaveEcoFpsState)
    set_int(L"GpuTuning", L"EcoFpsCap", cfg.gpu_tuning.eco_fps_cap_enabled ? 1 : 0);
    set_int(L"GpuTuning", L"CoreOffsetMhz", cfg.gpu_tuning.core_offset_mhz);
    set_int(L"GpuTuning", L"MemOffsetMhz", cfg.gpu_tuning.mem_offset_mhz);

    // Native System Optimizer
    set_int(L"Optimizer", L"CleanMask", static_cast<int>(cfg.optimizer_clean_mask & kAllCleanMask));

    return SaveIniDocAtomic(path, doc);
}

bool SaveAppConfig(const AppConfig& cfg) {
    return SaveAppConfigToPath(GetConfigFilePath(), cfg);
}

bool SaveEcoFpsState(bool active, uint32_t saved_pre_eco_fps) {
    ConfigLockGuard lock;
    std::wstring path = GetConfigFilePath();
    IniDoc doc;
    LoadIniDoc(path, doc);
    doc.Set(L"GpuTuning", L"EcoFpsCapActive", active ? L"1" : L"0");
    doc.Set(L"GpuTuning", L"SavedPreEcoFps", std::to_wstring(saved_pre_eco_fps));
    return SaveIniDocAtomic(path, doc);
}

bool SaveBacklightState(bool enabled, uint8_t brightness) {
    ConfigLockGuard lock;
    std::wstring path = GetConfigFilePath();
    IniDoc doc;
    LoadIniDoc(path, doc);
    doc.Set(L"Lighting", L"BacklightOn", enabled ? L"1" : L"0");
    doc.Set(L"Lighting", L"Brightness", std::to_wstring(std::min<uint8_t>(brightness, 100u)));
    return SaveIniDocAtomic(path, doc);
}

bool SetCleanCreekDirtyFlag(bool dirty) {
    return WriteConfigValue(L"CleanCreek", L"Active", dirty ? L"1" : L"0");
}

bool GetCleanCreekDirtyFlag() {
    return ReadConfigInt(L"CleanCreek", L"Active", 0) != 0;
}

std::wstring ReadConfigValue(const wchar_t* section, const wchar_t* key, const wchar_t* default_val) {
    if (!section || !key) return default_val ? default_val : L"";
    ConfigLockGuard lock;
    IniDoc doc;
    if (!LoadIniDoc(GetConfigFilePath(), doc)) {
        return default_val ? default_val : L"";
    }
    return doc.Get(section, key, default_val);
}

int ReadConfigInt(const wchar_t* section, const wchar_t* key, int default_val) {
    if (!section || !key) return default_val;
    ConfigLockGuard lock;
    IniDoc doc;
    if (!LoadIniDoc(GetConfigFilePath(), doc)) return default_val;
    return ReadIniIntRaw(doc, section, key, default_val);
}

bool WriteConfigValue(const wchar_t* section, const wchar_t* key, const wchar_t* value) {
    if (!section || !key) return false;
    ConfigLockGuard lock;
    std::wstring path = GetConfigFilePath();
    IniDoc doc;
    LoadIniDoc(path, doc);
    if (value) {
        doc.Set(section, key, value);
    } else {
        doc.Remove(section, key);
    }
    return SaveIniDocAtomic(path, doc);
}

bool WriteConfigBatch(
    const wchar_t* section,
    const std::vector<std::pair<std::wstring, std::wstring>>& updates,
    const std::vector<std::wstring>& removals) {
    if (!section) return false;
    ConfigLockGuard lock;
    std::wstring path = GetConfigFilePath();
    IniDoc doc;
    LoadIniDoc(path, doc);
    for (const auto& r : removals) {
        doc.Remove(section, r.c_str());
    }
    for (const auto& kv : updates) {
        doc.Set(section, kv.first.c_str(), kv.second);
    }
    return SaveIniDocAtomic(path, doc);
}

bool IsAutoStartTaskInstalled() {
    ComAutoInit com;
    if (!com.ok) return false;
    ComPtr<ITaskService> svc;
    ComPtr<ITaskFolder> root;
    if (FAILED(ConnectTaskSchedulerRoot(svc, root))) return false;

    ComPtr<IRegisteredTask> task;
    HRESULT hr = root->GetTask(BstrGuard(kTaskName), task.Put());
    return SUCCEEDED(hr) && static_cast<bool>(task);
}

bool SetAutoStartTask(bool enable, const std::wstring& exe_path, std::wstring& err) {
    if (!IsProcessElevated()) {
        err = L"Administrator privileges are required to register/remove the elevated startup task.";
        return false;
    }

    ComAutoInit com;
    if (!com.ok) {
        err = L"Failed to initialize COM for Windows Task Scheduler.";
        return false;
    }

    ComPtr<ITaskService> svc;
    ComPtr<ITaskFolder> root;
    HRESULT hr = ConnectTaskSchedulerRoot(svc, root);
    if (FAILED(hr)) {
        err = L"Failed to connect to Windows Task Scheduler (" + FormatHResult(hr) + L").";
        return false;
    }

    if (!enable) {
        hr = root->DeleteTask(BstrGuard(kTaskName), 0);
        if (SUCCEEDED(hr) ||
            hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ||
            hr == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND)) {
            return true;
        }
        err = L"Failed to delete scheduled startup task (" + FormatHResult(hr) + L").";
        return false;
    }

    if (exe_path.empty() || exe_path.find(L'"') != std::wstring::npos ||
        GetFileAttributesW(exe_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        err = L"Invalid executable path for scheduled startup task.";
        return false;
    }

    ComPtr<ITaskDefinition> def;
    hr = svc->NewTask(0, def.Put());
    if (FAILED(hr) || !def) {
        err = L"Failed to create Task Scheduler definition (" + FormatHResult(hr) + L").";
        return false;
    }

    ComPtr<IRegistrationInfo> reg;
    if (SUCCEEDED(def->get_RegistrationInfo(reg.Put())) && reg) {
        reg->put_Author(BstrGuard(L"BadOmen"));
        reg->put_Description(BstrGuard(L"Start BadOmen silently in tray with elevated hardware privileges"));
    }

    ComPtr<IPrincipal> principal;
    if (FAILED(def->get_Principal(principal.Put())) || !principal) {
        err = L"Failed to access Task Scheduler principal.";
        return false;
    }
    principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN);
    principal->put_RunLevel(TASK_RUNLEVEL_HIGHEST);

    ComPtr<ITaskSettings> settings;
    if (SUCCEEDED(def->get_Settings(settings.Put())) && settings) {
        settings->put_Enabled(VARIANT_TRUE);
        settings->put_StartWhenAvailable(VARIANT_TRUE);
        // Critical for laptops: allow starting on battery, never kill on AC unplug, and never kill after 72h.
        settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE);
        settings->put_StopIfGoingOnBatteries(VARIANT_FALSE);
        settings->put_ExecutionTimeLimit(BstrGuard(L"PT0S"));
        settings->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW);
        settings->put_AllowDemandStart(VARIANT_TRUE);
        settings->put_Hidden(VARIANT_FALSE);
    }

    ComPtr<ITriggerCollection> triggers;
    ComPtr<ITrigger> trigger;
    ComPtr<ILogonTrigger> logon_trig;
    if (FAILED(def->get_Triggers(triggers.Put())) || !triggers ||
        FAILED(triggers->Create(TASK_TRIGGER_LOGON, trigger.Put())) || !trigger ||
        FAILED(trigger->QueryInterface(IID_ILogonTrigger, reinterpret_cast<void**>(logon_trig.Put()))) || !logon_trig) {
        err = L"Failed to configure logon trigger for startup task.";
        return false;
    }
    logon_trig->put_Id(BstrGuard(L"BadOmenLogonTrigger"));
    logon_trig->put_Enabled(VARIANT_TRUE);

    ComPtr<IActionCollection> actions;
    ComPtr<IAction> action;
    ComPtr<IExecAction> exec;
    if (FAILED(def->get_Actions(actions.Put())) || !actions ||
        FAILED(actions->Create(TASK_ACTION_EXEC, action.Put())) || !action ||
        FAILED(action->QueryInterface(IID_IExecAction, reinterpret_cast<void**>(exec.Put()))) || !exec) {
        err = L"Failed to configure exec action for startup task.";
        return false;
    }
    exec->put_Path(BstrGuard(exe_path.c_str()));
    exec->put_Arguments(BstrGuard(L"--tray --boot"));
    size_t slash = exe_path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        std::wstring wd = exe_path.substr(0, slash);
        exec->put_WorkingDirectory(BstrGuard(wd.c_str()));
    }

    VARIANT empty;
    VariantInit(&empty);
    ComPtr<IRegisteredTask> registered;
    hr = root->RegisterTaskDefinition(
        BstrGuard(kTaskName),
        def.Get(),
        TASK_CREATE_OR_UPDATE,
        empty,
        empty,
        TASK_LOGON_INTERACTIVE_TOKEN,
        empty,
        registered.Put());
    if (FAILED(hr)) {
        err = L"Failed to register scheduled startup task (" + FormatHResult(hr) + L").";
        return false;
    }
    return true;
}

}  // namespace badomen
