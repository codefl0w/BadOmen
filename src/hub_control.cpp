#include "hub_control.h"
#include "config.h"
#include "wmi_bios.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <oleauto.h>
#include <taskschd.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <sstream>
#include <utility>

#pragma comment(lib, "taskschd.lib")

namespace badomen {

namespace {

constexpr const wchar_t* kBackupSection = L"OfficialHubBackup";
constexpr const wchar_t* kSystemAppDataRoot =
    L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\"
    L"AppModel\\SystemAppData";
constexpr const wchar_t* kBgAccessRoot =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\BackgroundAccessApplications";
constexpr const wchar_t* kDefaultOmenPackageFamily =
    L"AD2F1837.OMENCommandCenter_v10z8vjag6ke6";

// All user-mode HP OMEN, HSA, telemetry, and companion bloat services.
// Intentionally excludes kernel drivers (WmiAcpi, HPCustomCapDriver, HPOmenCustomCapDriver,
// OMENLighting, HpReadHWData), audio services (Realtek/DTS), and HP printer services.
const wchar_t* const kHpServiceNames[] = {
    L"HPOmenCap",                          // HP Omen HSA Service (OmenCap.exe)
    L"HpTouchpointAnalyticsService",       // HP Insights Analytics (TouchpointAnalyticsClientService.exe)
    L"HPAppHelperCap",                     // HP App Helper HSA Service (AppHelperCap.exe)
    L"HPSysInfoCap",                       // HP System Info HSA Service (SysInfoCap.exe + BridgeCommunication.exe)
    L"HPNetworkCap",                       // HP Network HSA Service (NetworkCap.exe)
    L"HPDiagsCap",                         // HP Diagnostics HSA Service (DiagsCap.exe)
    L"HPAudioAnalytics",                   // HP Audio Analytics telemetry service
    L"HPSupportSolutionsFrameworkService", // HP Support Solutions Framework background service
    L"HPCommRecovery",                     // HP Comm Recovery / Connection Optimizer service
};

// All HP OMEN Gaming Hub & companion HP HSA/Analytics processes.
const wchar_t* const kHpProcessNames[] = {
    L"OmenCommandCenterBackground.exe",
    L"OmenBGMonitor.exe",
    L"OmenInstallMonitor.exe",
    L"OverlayHelper.exe",
    L"OMENOverlay.exe",
    L"OMENOverlayLauncher.exe",
    L"OMENKeyboardRemapLauncher.exe",
    L"OMENKeyboardRemapper.exe",
    L"OmenCommandCenter.exe",
    L"HP.Omen.OmenCommandCenter.exe",
    L"HP.Omen.Application.Background.Tasks.Container.exe",
    L"OMENGearSwitch.exe",
    L"OMENGearSwitchLauncher.exe",
    L"OMENLCDDisplayHelper.exe",
    L"omenmqtt.exe",
    L"OmenAutoOC.exe",
    L"OmenAutoOcHelper.exe",
    L"OmenAutoOcUI.exe",
    L"SystemOptimizer.exe",
    L"OmenLightStudio.exe",
    L"LightStudioBackground.exe",
    L"OmenCap.exe",
    L"AppHelperCap.exe",
    L"SysInfoCap.exe",
    L"NetworkCap.exe",
    L"DiagsCap.exe",
    L"BridgeCommunication.exe",
    L"TouchpointAnalyticsClientService.exe",
};

const wchar_t* const kOmenTaskPrefixes[] = {
    L"OmenInstallMonitor",
    L"OmenOverlay",
    L"KeyboardRemap",
    L"HPAppHelper",
    L"HPSupportAssistant",
};

std::wstring ToLower(std::wstring s) {
    for (wchar_t& ch : s) ch = static_cast<wchar_t>(towlower(ch));
    return s;
}

bool StartsWithCaseInsensitive(const std::wstring& text, const wchar_t* prefix) {
    std::wstring lo = ToLower(text);
    std::wstring lp = ToLower(prefix);
    return lo.size() >= lp.size() && lo.compare(0, lp.size(), lp) == 0;
}

// ============================================================================
// Native Windows Task Scheduler 2.0 COM Helpers (100% locale-independent, zero schtasks.exe)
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

bool ConnectTaskSchedulerRoot(ComPtr<ITaskService>& out_svc, ComPtr<ITaskFolder>& out_root) {
    if (FAILED(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER,
                                IID_ITaskService, reinterpret_cast<void**>(out_svc.Put()))) || !out_svc) {
        return false;
    }
    VARIANT empty;
    VariantInit(&empty);
    if (FAILED(out_svc->Connect(empty, empty, empty, empty))) return false;
    if (FAILED(out_svc->GetFolder(BstrGuard(L"\\"), out_root.Put())) || !out_root) return false;
    return true;
}

struct TaskEntry {
    std::wstring name;
    bool disabled = false;
};

void CollectOmenTasksRecursive(ITaskFolder* folder, int depth, std::vector<TaskEntry>& out) {
    if (!folder || depth > 3) return;

    ComPtr<IRegisteredTaskCollection> col;
    if (SUCCEEDED(folder->GetTasks(TASK_ENUM_HIDDEN, col.Put())) && col) {
        LONG count = 0;
        if (SUCCEEDED(col->get_Count(&count))) {
            for (LONG i = 1; i <= count; ++i) {
                VARIANT idx;
                VariantInit(&idx);
                idx.vt = VT_I4;
                idx.lVal = i;
                ComPtr<IRegisteredTask> task;
                if (FAILED(col->get_Item(idx, task.Put())) || !task) continue;

                BSTR bpath = nullptr;
                if (FAILED(task->get_Path(&bpath)) || !bpath) continue;
                std::wstring tpath(bpath, SysStringLen(bpath));
                SysFreeString(bpath);

                if (!IsTargetOmenTaskName(tpath)) continue;

                TaskEntry te{};
                te.name = tpath;
                while (!te.name.empty() && te.name.front() == L'\\') te.name.erase(te.name.begin());
                VARIANT_BOOL enabled = VARIANT_TRUE;
                if (SUCCEEDED(task->get_Enabled(&enabled))) {
                    te.disabled = (enabled == VARIANT_FALSE);
                }

                bool dup = false;
                for (const auto& ex : out) {
                    if (_wcsicmp(ex.name.c_str(), te.name.c_str()) == 0) {
                        dup = true;
                        break;
                    }
                }
                if (!dup) out.push_back(std::move(te));
            }
        }
    }

    if (depth >= 3) return;
    ComPtr<ITaskFolderCollection> subs;
    if (SUCCEEDED(folder->GetFolders(0, subs.Put())) && subs) {
        LONG fcount = 0;
        if (SUCCEEDED(subs->get_Count(&fcount))) {
            for (LONG i = 1; i <= fcount; ++i) {
                VARIANT idx;
                VariantInit(&idx);
                idx.vt = VT_I4;
                idx.lVal = i;
                ComPtr<ITaskFolder> sub;
                if (FAILED(subs->get_Item(idx, sub.Put())) || !sub) continue;

                BSTR bname = nullptr;
                if (SUCCEEDED(sub->get_Name(&bname)) && bname) {
                    std::wstring fname(bname, SysStringLen(bname));
                    SysFreeString(bname);
                    // Skip Windows' massive \Microsoft subtree (never hosts HP/OMEN tasks).
                    if (depth == 0 && _wcsicmp(fname.c_str(), L"Microsoft") == 0) continue;
                }
                CollectOmenTasksRecursive(sub.Get(), depth + 1, out);
            }
        }
    }
}

std::vector<TaskEntry> EnumerateOmenScheduledTasks() {
    std::vector<TaskEntry> tasks;
    ComAutoInit com;
    if (!com.ok) return tasks;

    ComPtr<ITaskService> svc;
    ComPtr<ITaskFolder> root;
    if (!ConnectTaskSchedulerRoot(svc, root)) return tasks;

    CollectOmenTasksRecursive(root.Get(), 0, tasks);
    return tasks;
}

bool SetScheduledTaskEnabled(ITaskFolder* root, const std::wstring& task_name, bool enable) {
    if (!root || task_name.empty()) return false;
    std::wstring rel = task_name;
    while (!rel.empty() && rel.front() == L'\\') rel.erase(rel.begin());
    ComPtr<IRegisteredTask> task;
    if (FAILED(root->GetTask(BstrGuard(rel.c_str()), task.Put())) || !task) return false;
    return SUCCEEDED(task->put_Enabled(enable ? VARIANT_TRUE : VARIANT_FALSE));
}

void RunScheduledTask(ITaskFolder* root, const std::wstring& task_name) {
    if (!root || task_name.empty()) return;
    std::wstring rel = task_name;
    while (!rel.empty() && rel.front() == L'\\') rel.erase(rel.begin());
    ComPtr<IRegisteredTask> task;
    if (FAILED(root->GetTask(BstrGuard(rel.c_str()), task.Put())) || !task) return;
    VARIANT empty;
    VariantInit(&empty);
    ComPtr<IRunningTask> running;
    task->Run(empty, running.Put());
}

void EnableDebugPrivilegeBestEffort() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) return;
    TOKEN_PRIVILEGES tp{};
    if (LookupPrivilegeValueW(nullptr, SE_DEBUG_NAME, &tp.Privileges[0].Luid)) {
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        AdjustTokenPrivileges(tok, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    }
    CloseHandle(tok);
}

struct ServiceInfo {
    bool exists = false;
    bool running = false;
    bool disabled = false;
    DWORD start_type = SERVICE_AUTO_START;
};

ServiceInfo QueryServiceInfo(SC_HANDLE scm, const wchar_t* svc_name) {
    ServiceInfo info{};
    if (!scm) return info;
    SC_HANDLE svc = OpenServiceW(scm, svc_name, SERVICE_QUERY_STATUS | SERVICE_QUERY_CONFIG);
    if (!svc) return info;

    info.exists = true;
    SERVICE_STATUS_PROCESS ssp{};
    DWORD needed = 0;
    if (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO,
                             reinterpret_cast<LPBYTE>(&ssp), sizeof(ssp), &needed)) {
        info.running = (ssp.dwCurrentState == SERVICE_RUNNING ||
                        ssp.dwCurrentState == SERVICE_START_PENDING);
    }
    QueryServiceConfigW(svc, nullptr, 0, &needed);
    if (needed > 0) {
        std::vector<BYTE> buf(needed);
        auto* cfg = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buf.data());
        if (QueryServiceConfigW(svc, cfg, needed, &needed)) {
            info.start_type = cfg->dwStartType;
            info.disabled = (cfg->dwStartType == SERVICE_DISABLED);
        }
    }
    CloseServiceHandle(svc);
    return info;
}

bool ConfigureServiceStartType(SC_HANDLE scm, const wchar_t* svc_name, DWORD start_type, std::wstring& err) {
    SC_HANDLE svc = OpenServiceW(scm, svc_name, SERVICE_CHANGE_CONFIG);
    if (!svc) {
        DWORD le = GetLastError();
        if (le == ERROR_SERVICE_DOES_NOT_EXIST) return true;
        err = L"Failed to open service " + std::wstring(svc_name) + L" (error " + std::to_wstring(le) + L").";
        return false;
    }
    BOOL ok = ChangeServiceConfigW(svc, SERVICE_NO_CHANGE, start_type, SERVICE_NO_CHANGE,
                                   nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    DWORD le = ok ? 0 : GetLastError();
    CloseServiceHandle(svc);
    if (!ok) {
        err = L"ChangeServiceConfigW failed for " + std::wstring(svc_name) + L" (error " + std::to_wstring(le) + L").";
        return false;
    }
    return true;
}

void IssueServiceStop(SC_HANDLE scm, const wchar_t* svc_name) {
    SC_HANDLE svc = OpenServiceW(scm, svc_name, SERVICE_STOP | SERVICE_QUERY_STATUS);
    if (!svc) return;
    SERVICE_STATUS ss{};
    ControlService(svc, SERVICE_CONTROL_STOP, &ss);
    CloseServiceHandle(svc);
}

void IssueServiceStart(SC_HANDLE scm, const wchar_t* svc_name) {
    SC_HANDLE svc = OpenServiceW(scm, svc_name, SERVICE_START);
    if (!svc) return;
    StartServiceW(svc, 0, nullptr);
    CloseServiceHandle(svc);
}

// Disables & stops all installed HP services in parallel so waiting takes <= 2.5s total.
// Continues best-effort across all services so one protected service never aborts the rest.
bool DisableAndStopAllHpServices(bool& out_changed, std::wstring& first_err) {
    out_changed = false;
    first_err.clear();
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) {
        first_err = L"Failed to open Service Control Manager.";
        return false;
    }

    std::vector<std::pair<std::wstring, std::wstring>> backup_updates;
    std::vector<const wchar_t*> stopping;

    for (const wchar_t* svc_name : kHpServiceNames) {
        ServiceInfo info = QueryServiceInfo(scm, svc_name);
        if (!info.exists) continue;

        // Back up original StartType once (including pre-disabled services as SERVICE_DISABLED
        // so Restore never re-enables services the user manually disabled before BadOmen).
        std::wstring bk_key = std::wstring(L"SvcStart_") + svc_name;
        if (ReadConfigInt(kBackupSection, bk_key.c_str(), -1) < 0) {
            backup_updates.emplace_back(bk_key, std::to_wstring(info.start_type));
        }
        if (ToLower(svc_name) == L"hpomencap" && !info.disabled &&
            ReadConfigInt(kBackupSection, L"HPOmenCapStartType", -1) < 0) {
            backup_updates.emplace_back(L"HPOmenCapStartType", std::to_wstring(info.start_type));
        }

        if (!info.disabled) {
            std::wstring svc_err;
            if (ConfigureServiceStartType(scm, svc_name, SERVICE_DISABLED, svc_err)) {
                out_changed = true;
            } else if (first_err.empty()) {
                first_err = svc_err;
            }
        }
        if (info.running) {
            IssueServiceStop(scm, svc_name);
            stopping.push_back(svc_name);
            out_changed = true;
        }
    }

    backup_updates.emplace_back(L"HasSvcBackup", L"1");
    WriteConfigBatch(kBackupSection, backup_updates);

    // Wait briefly in a single shared loop for all stopping services to settle.
    for (int i = 0; i < 20 && !stopping.empty(); ++i) {
        Sleep(120);
        stopping.erase(
            std::remove_if(stopping.begin(), stopping.end(), [&](const wchar_t* name) {
                return !QueryServiceInfo(scm, name).running;
            }),
            stopping.end());
    }

    CloseServiceHandle(scm);
    return true;
}

int TerminateHpProcesses() {
    EnableDebugPrivilegeBestEffort();
    int killed = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (IsTargetHpProcessName(pe.szExeFile)) {
                HANDLE hp = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
                if (hp) {
                    if (TerminateProcess(hp, 0)) ++killed;
                    CloseHandle(hp);
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return killed;
}

std::vector<std::wstring> EnumMatchingSubkeys(HKEY root, const wchar_t* path) {
    std::vector<std::wstring> out;
    HKEY hk = nullptr;
    if (RegOpenKeyExW(root, path, 0, KEY_ENUMERATE_SUB_KEYS, &hk) != ERROR_SUCCESS) {
        return out;
    }
    wchar_t name[256];
    for (DWORD idx = 0;; ++idx) {
        DWORD len = 256;
        LONG rc = RegEnumKeyExW(hk, idx, name, &len, nullptr, nullptr, nullptr, nullptr);
        if (rc != ERROR_SUCCESS) break;
        std::wstring s(name, len);
        if (IsTargetHpUwpPackage(s)) out.push_back(std::move(s));
    }
    RegCloseKey(hk);
    return out;
}

bool ReadRegDword(HKEY root, const std::wstring& path, const wchar_t* val_name, DWORD& out_val) {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(root, path.c_str(), 0, KEY_QUERY_VALUE, &hk) != ERROR_SUCCESS) return false;
    DWORD val = 0, sz = sizeof(val), type = 0;
    bool ok = (RegQueryValueExW(hk, val_name, nullptr, &type, reinterpret_cast<LPBYTE>(&val), &sz) == ERROR_SUCCESS &&
               type == REG_DWORD);
    RegCloseKey(hk);
    if (ok) out_val = val;
    return ok;
}

bool WriteRegDword(HKEY root, const std::wstring& path, const wchar_t* val_name, DWORD val, bool create_key = false) {
    HKEY hk = nullptr;
    LONG rc = create_key
                  ? RegCreateKeyExW(root, path.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &hk, nullptr)
                  : RegOpenKeyExW(root, path.c_str(), 0, KEY_SET_VALUE, &hk);
    if (rc != ERROR_SUCCESS) return false;
    bool ok = (RegSetValueExW(hk, val_name, 0, REG_DWORD,
                              reinterpret_cast<const BYTE*>(&val), sizeof(val)) == ERROR_SUCCESS);
    RegCloseKey(hk);
    return ok;
}

void DeleteRegValue(HKEY root, const std::wstring& path, const wchar_t* val_name) {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(root, path.c_str(), 0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS) {
        RegDeleteValueW(hk, val_name);
        RegCloseKey(hk);
    }
}

bool IsUwpBackgroundOrStartupActive() {
    // 1. Check UWP StartupTasks under SystemAppData\AD2F1837.OMEN*
    for (const auto& pkg : EnumMatchingSubkeys(HKEY_CURRENT_USER, kSystemAppDataRoot)) {
        std::wstring task_path = std::wstring(kSystemAppDataRoot) + L"\\" + pkg + L"\\OmenBackground";
        DWORD st = 0;
        if (ReadRegDword(HKEY_CURRENT_USER, task_path, L"State", st)) {
            // 0 = Disabled, 1 = DisabledByUser, 2 = Enabled, 3 = DisabledByPolicy, 4 = EnabledByPolicy
            if (st == 2 || st == 4) return true;
        }
    }

    // 2. Check UWP BackgroundAccessApplications (blocks LaunchBackgroundTaskForUserPresence etc.)
    for (const auto& pkg : EnumMatchingSubkeys(HKEY_CURRENT_USER, kBgAccessRoot)) {
        std::wstring bg_path = std::wstring(kBgAccessRoot) + L"\\" + pkg;
        DWORD dis = 0, dis_user = 0;
        bool has_dis = ReadRegDword(HKEY_CURRENT_USER, bg_path, L"Disabled", dis);
        bool has_dis_u = ReadRegDword(HKEY_CURRENT_USER, bg_path, L"DisabledByUser", dis_user);
        if (!has_dis || dis == 0 || !has_dis_u || dis_user == 0) {
            return true;
        }
    }
    return false;
}

void AppendUniquePipeItem(std::wstring& list, const std::wstring& item) {
    if (item.empty()) return;
    std::wstring low_list = L"|" + ToLower(list) + L"|";
    std::wstring low_item = L"|" + ToLower(item) + L"|";
    if (low_list.find(low_item) != std::wstring::npos) return;
    if (!list.empty()) list += L"|";
    list += item;
}

bool DisableUwpStartupAndBackground() {
    bool changed = false;
    std::vector<std::pair<std::wstring, std::wstring>> updates;

    // 1. Disable UWP StartupTask (OmenBackground\State = 1) with per-package backup.
    auto app_pkgs = EnumMatchingSubkeys(HKEY_CURRENT_USER, kSystemAppDataRoot);
    std::wstring saved_startup_pkgs = ReadConfigValue(kBackupSection, L"UwpStartupPkgs", L"");
    for (const auto& pkg : app_pkgs) {
        std::wstring task_path = std::wstring(kSystemAppDataRoot) + L"\\" + pkg + L"\\OmenBackground";
        DWORD uwp_state = 0;
        if (ReadRegDword(HKEY_CURRENT_USER, task_path, L"State", uwp_state)) {
            std::wstring per_pkg_key = L"UwpStartup_" + pkg;
            if (ReadConfigInt(kBackupSection, per_pkg_key.c_str(), -1) < 0) {
                updates.emplace_back(per_pkg_key, std::to_wstring(uwp_state));
            }
            if (ReadConfigInt(kBackupSection, L"HasUwpStartupState", 0) == 0) {
                updates.emplace_back(L"UwpStartupState", std::to_wstring(uwp_state));
                updates.emplace_back(L"HasUwpStartupState", L"1");
            }
            AppendUniquePipeItem(saved_startup_pkgs, pkg);
            if (uwp_state != 1) {
                WriteRegDword(HKEY_CURRENT_USER, task_path, L"State", 1 /* DisabledByUser */);
                changed = true;
            }
        }
    }
    if (!saved_startup_pkgs.empty()) {
        updates.emplace_back(L"UwpStartupPkgs", saved_startup_pkgs);
    }

    // 2. Disable UWP Background Tasks (LaunchBackgroundTaskForUserPresence / LaunchBackgroundProcessTask).
    auto bg_pkgs = EnumMatchingSubkeys(HKEY_CURRENT_USER, kBgAccessRoot);
    for (const auto& ap : app_pkgs) {
        bool found = false;
        for (const auto& bp : bg_pkgs) {
            if (_wcsicmp(bp.c_str(), ap.c_str()) == 0) {
                found = true;
                break;
            }
        }
        if (!found) bg_pkgs.push_back(ap);
    }

    std::wstring saved_bg_list = ReadConfigValue(kBackupSection, L"BgAccessPkgs", L"");
    for (const auto& pkg : bg_pkgs) {
        std::wstring bg_path = std::wstring(kBgAccessRoot) + L"\\" + pkg;
        DWORD dis = 0, dis_u = 0;
        bool has_dis = ReadRegDword(HKEY_CURRENT_USER, bg_path, L"Disabled", dis);
        bool has_dis_u = ReadRegDword(HKEY_CURRENT_USER, bg_path, L"DisabledByUser", dis_u);

        // Save original state once per package so repeated boot enforcement never clobbers backup.
        std::wstring bk_key = L"BgOrig_" + pkg;
        if (ReadConfigValue(kBackupSection, bk_key.c_str(), L"").empty()) {
            std::wstring val = std::to_wstring(has_dis ? static_cast<int>(dis) : -1) + L"," +
                               std::to_wstring(has_dis_u ? static_cast<int>(dis_u) : -1);
            updates.emplace_back(bk_key, val);
        }
        AppendUniquePipeItem(saved_bg_list, pkg);

        if (!has_dis || dis != 1) {
            WriteRegDword(HKEY_CURRENT_USER, bg_path, L"Disabled", 1, true);
            changed = true;
        }
        if (!has_dis_u || dis_u != 1) {
            WriteRegDword(HKEY_CURRENT_USER, bg_path, L"DisabledByUser", 1, true);
            changed = true;
        }
    }

    if (!saved_bg_list.empty()) {
        updates.emplace_back(L"BgAccessPkgs", saved_bg_list);
    }
    if (!updates.empty()) {
        WriteConfigBatch(kBackupSection, updates);
    }
    return changed;
}

void RestoreUwpStartupAndBackground(std::vector<std::wstring>& out_backup_keys_to_clear) {
    // 1. Restore UWP StartupTask state (prefer per-package keys; fall back to legacy global key).
    std::wstring startup_list = ReadConfigValue(kBackupSection, L"UwpStartupPkgs", L"");
    std::vector<std::wstring> startup_pkgs;
    {
        std::wistringstream iss(startup_list);
        std::wstring item;
        while (std::getline(iss, item, L'|')) {
            if (!item.empty()) startup_pkgs.push_back(item);
        }
    }
    bool has_legacy_uwp = ReadConfigInt(kBackupSection, L"HasUwpStartupState", 0) != 0;
    DWORD legacy_uwp = static_cast<DWORD>(ReadConfigInt(kBackupSection, L"UwpStartupState", 0));

    if (startup_pkgs.empty() && has_legacy_uwp) {
        startup_pkgs = EnumMatchingSubkeys(HKEY_CURRENT_USER, kSystemAppDataRoot);
        if (startup_pkgs.empty()) startup_pkgs.push_back(kDefaultOmenPackageFamily);
    }
    for (const auto& pkg : startup_pkgs) {
        std::wstring per_pkg_key = L"UwpStartup_" + pkg;
        int saved = ReadConfigInt(kBackupSection, per_pkg_key.c_str(), -1);
        DWORD target_state = (saved >= 0) ? static_cast<DWORD>(saved) : legacy_uwp;
        if (saved >= 0 || has_legacy_uwp) {
            std::wstring task_path = std::wstring(kSystemAppDataRoot) + L"\\" + pkg + L"\\OmenBackground";
            WriteRegDword(HKEY_CURRENT_USER, task_path, L"State", target_state);
        }
        out_backup_keys_to_clear.push_back(per_pkg_key);
    }
    out_backup_keys_to_clear.push_back(L"UwpStartupPkgs");
    out_backup_keys_to_clear.push_back(L"HasUwpStartupState");
    out_backup_keys_to_clear.push_back(L"UwpStartupState");

    // 2. Restore UWP BackgroundAccessApplications values.
    std::wstring bg_list = ReadConfigValue(kBackupSection, L"BgAccessPkgs", L"");
    std::vector<std::wstring> pkgs;
    {
        std::wistringstream iss(bg_list);
        std::wstring item;
        while (std::getline(iss, item, L'|')) {
            if (!item.empty()) pkgs.push_back(item);
        }
    }
    if (pkgs.empty()) {
        pkgs = EnumMatchingSubkeys(HKEY_CURRENT_USER, kBgAccessRoot);
    }

    for (const auto& pkg : pkgs) {
        std::wstring bg_path = std::wstring(kBgAccessRoot) + L"\\" + pkg;
        std::wstring bk_key = L"BgOrig_" + pkg;
        std::wstring bk_val = ReadConfigValue(kBackupSection, bk_key.c_str(), L"");
        int orig_dis = -1, orig_dis_u = -1;
        if (!bk_val.empty()) {
            swscanf_s(bk_val.c_str(), L"%d,%d", &orig_dis, &orig_dis_u);
        }
        if (orig_dis < 0) DeleteRegValue(HKEY_CURRENT_USER, bg_path, L"Disabled");
        else WriteRegDword(HKEY_CURRENT_USER, bg_path, L"Disabled", static_cast<DWORD>(orig_dis));

        if (orig_dis_u < 0) DeleteRegValue(HKEY_CURRENT_USER, bg_path, L"DisabledByUser");
        else WriteRegDword(HKEY_CURRENT_USER, bg_path, L"DisabledByUser", static_cast<DWORD>(orig_dis_u));

        out_backup_keys_to_clear.push_back(bk_key);
    }
    out_backup_keys_to_clear.push_back(L"BgAccessPkgs");
}

bool DisableAllComponentsImpl(bool mark_disabled_flag, bool& out_took_action, std::wstring& err) {
    out_took_action = false;
    err.clear();
    if (!IsProcessElevated()) {
        err = L"Administrator privileges are required to disable official OMEN Hub & HP services.";
        return false;
    }

    // 1. Backup & disable all installed HP services in parallel BEFORE killing processes
    //    (prevents SCM failure recovery actions from restarting stopped service EXEs).
    bool svc_changed = false;
    std::wstring svc_err;
    if (!DisableAndStopAllHpServices(svc_changed, svc_err)) {
        err = svc_err;
        return false;
    }
    if (svc_changed) out_took_action = true;

    // 2. Disable UWP StartupTask & BackgroundAccessApplications so BrokerInfrastructure cannot
    //    respawn OmenCommandCenterBackground.exe on logon / screen unlock.
    if (DisableUwpStartupAndBackground()) {
        out_took_action = true;
    }

    // 3. Backup & disable any enabled OMEN/HP scheduled tasks via Task Scheduler 2.0 COM.
    std::wstring saved_tasks = ReadConfigValue(kBackupSection, L"DisabledTasks", L"");
    bool task_changed = false;
    {
        ComAutoInit com;
        ComPtr<ITaskService> tsvc;
        ComPtr<ITaskFolder> troot;
        if (com.ok && ConnectTaskSchedulerRoot(tsvc, troot)) {
            std::vector<TaskEntry> tasks;
            CollectOmenTasksRecursive(troot.Get(), 0, tasks);
            for (const auto& t : tasks) {
                if (!t.disabled) {
                    if (SetScheduledTaskEnabled(troot.Get(), t.name, false)) {
                        AppendUniquePipeItem(saved_tasks, t.name);
                        task_changed = true;
                        out_took_action = true;
                    }
                }
            }
        }
    }

    std::vector<std::pair<std::wstring, std::wstring>> final_updates;
    final_updates.emplace_back(L"HasTaskBackup", L"1");
    if (task_changed && !saved_tasks.empty()) {
        final_updates.emplace_back(L"DisabledTasks", saved_tasks);
    }

    // 4. Terminate any remaining HP/OMEN background processes (including stubborn service children
    //    such as BridgeCommunication.exe or OmenCommandCenterBackground.exe).
    if (TerminateHpProcesses() > 0) {
        out_took_action = true;
    }

    if (mark_disabled_flag) {
        final_updates.emplace_back(L"Disabled", L"1");
    }
    WriteConfigBatch(kBackupSection, final_updates);

    if (!svc_err.empty()) {
        err = svc_err;
        return false;
    }
    return true;
}

}  // namespace

bool IsTargetHpServiceName(const std::wstring& svc_name) {
    std::wstring lo = ToLower(svc_name);
    for (const wchar_t* target : kHpServiceNames) {
        if (lo == ToLower(target)) return true;
    }
    return false;
}

bool IsTargetHpProcessName(const std::wstring& exe_name) {
    std::wstring lo = ToLower(exe_name);
    for (const wchar_t* target : kHpProcessNames) {
        if (lo == ToLower(target)) return true;
    }
    return false;
}

bool IsTargetOmenTaskName(const std::wstring& task_name) {
    std::wstring clean = task_name;
    while (!clean.empty() && clean.front() == L'\\') clean.erase(clean.begin());
    size_t last_slash = clean.find_last_of(L'\\');
    std::wstring leaf = (last_slash == std::wstring::npos) ? clean : clean.substr(last_slash + 1);
    for (const wchar_t* pfx : kOmenTaskPrefixes) {
        if (StartsWithCaseInsensitive(clean, pfx) || StartsWithCaseInsensitive(leaf, pfx)) return true;
    }
    return false;
}

bool IsTargetHpUwpPackage(const std::wstring& pkg_family_name) {
    return StartsWithCaseInsensitive(pkg_family_name, L"AD2F1837.OMEN") ||
           StartsWithCaseInsensitive(pkg_family_name, L"AD2F1837.myHP");
}

bool IsOfficialHubDisabledInConfig() {
    return ReadConfigInt(kBackupSection, L"Disabled", 0) != 0;
}

OfficialHubStatus QueryOfficialHubStatus() {
    OfficialHubStatus st{};
    st.disabled_by_badomen = IsOfficialHubDisabledInConfig();

    // 1. Scan running HP / OMEN processes
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do {
                if (IsTargetHpProcessName(pe.szExeFile)) {
                    ++st.running_processes;
                    st.running_proc_names.push_back(pe.szExeFile);
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }

    // 2. Inspect all installed HP HSA / Analytics / OMEN services
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (scm) {
        for (const wchar_t* svc_name : kHpServiceNames) {
            ServiceInfo info = QueryServiceInfo(scm, svc_name);
            if (!info.exists) continue;
            ++st.total_hp_services;
            st.installed_service_names.push_back(svc_name);
            if (info.running) ++st.running_hp_services;
            if (info.disabled) {
                ++st.disabled_hp_services;
            } else {
                ++st.enabled_hp_services;
            }
            if (info.running || !info.disabled) {
                st.active_service_names.push_back(svc_name);
            }
        }
        CloseServiceHandle(scm);
    }

    // 3. Check OMEN / HP scheduled tasks
    for (const auto& t : EnumerateOmenScheduledTasks()) {
        st.task_names.push_back(t.name);
        if (t.disabled) ++st.disabled_tasks;
        else ++st.enabled_tasks;
    }

    // 4. Check UWP StartupTask & BackgroundAccessApplications state
    st.uwp_bg_active = IsUwpBackgroundOrStartupActive();

    return st;
}

bool DisableOfficialOmenHub(std::wstring& err) {
    bool took_action = false;
    return DisableAllComponentsImpl(true, took_action, err);
}

bool EnforceOfficialOmenHubDisabled(bool& out_took_action, std::wstring& err) {
    out_took_action = false;
    if (!IsOfficialHubDisabledInConfig()) return true;
    return DisableAllComponentsImpl(false, out_took_action, err);
}

bool RestoreOfficialOmenHub(std::wstring& err) {
    err.clear();
    if (!IsProcessElevated()) {
        err = L"Administrator privileges are required to restore official OMEN Hub & HP services.";
        return false;
    }

    std::wstring first_err;
    std::vector<std::wstring> keys_to_clear;

    // 1. Restore all installed HP services best-effort without aborting on a single failing service.
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) {
        first_err = L"Failed to open Service Control Manager.";
    } else {
        const bool has_svc_backup = ReadConfigInt(kBackupSection, L"HasSvcBackup", 0) != 0;
        for (const wchar_t* svc_name : kHpServiceNames) {
            std::wstring bk_key = std::wstring(L"SvcStart_") + svc_name;
            keys_to_clear.push_back(bk_key);

            ServiceInfo info = QueryServiceInfo(scm, svc_name);
            if (!info.exists) continue;

            int saved_start = ReadConfigInt(kBackupSection, bk_key.c_str(), -1);
            if (saved_start < 0 && ToLower(svc_name) == L"hpomencap") {
                saved_start = ReadConfigInt(kBackupSection, L"HPOmenCapStartType", -1);
            }

            // If user had manually disabled this service before BadOmen, respect that backup.
            if (saved_start == static_cast<int>(SERVICE_DISABLED)) {
                continue;
            }

            // Restore backed-up start type; fall back to AUTO_START only when no backup exists at all.
            if (saved_start >= 0 || (!has_svc_backup && info.disabled)) {
                DWORD restore_start = (saved_start >= 0)
                                          ? static_cast<DWORD>(saved_start)
                                          : SERVICE_AUTO_START;
                std::wstring svc_err;
                if (ConfigureServiceStartType(scm, svc_name, restore_start, svc_err)) {
                    if (restore_start == SERVICE_AUTO_START) {
                        IssueServiceStart(scm, svc_name);
                    }
                } else if (first_err.empty()) {
                    first_err = svc_err;
                }
            }
        }
        CloseServiceHandle(scm);
    }
    keys_to_clear.push_back(L"HPOmenCapStartType");
    keys_to_clear.push_back(L"HasSvcBackup");

    // 2. Re-enable saved scheduled tasks via native Task Scheduler 2.0 COM.
    std::vector<std::wstring> to_enable;
    std::wstring saved_tasks = ReadConfigValue(kBackupSection, L"DisabledTasks", L"");
    const bool has_task_backup = ReadConfigInt(kBackupSection, L"HasTaskBackup", 0) != 0;
    {
        std::wistringstream iss(saved_tasks);
        std::wstring item;
        while (std::getline(iss, item, L'|')) {
            if (!item.empty()) to_enable.push_back(item);
        }
    }
    {
        ComAutoInit com;
        ComPtr<ITaskService> tsvc;
        ComPtr<ITaskFolder> troot;
        if (com.ok && ConnectTaskSchedulerRoot(tsvc, troot)) {
            if (to_enable.empty() && !has_task_backup) {
                std::vector<TaskEntry> cur_tasks;
                CollectOmenTasksRecursive(troot.Get(), 0, cur_tasks);
                for (const auto& t : cur_tasks) {
                    if (t.disabled) to_enable.push_back(t.name);
                }
            }
            for (const auto& name : to_enable) {
                SetScheduledTaskEnabled(troot.Get(), name, true);
                if (name.find(L"CustomEvent") == std::wstring::npos) {
                    RunScheduledTask(troot.Get(), name);
                }
            }
        }
    }
    keys_to_clear.push_back(L"DisabledTasks");
    keys_to_clear.push_back(L"HasTaskBackup");

    // 3. Restore UWP StartupTask & BackgroundAccessApplications permissions.
    RestoreUwpStartupAndBackground(keys_to_clear);

    // Clear Disabled flag immediately so boot enforcement stops; purge stale backups on clean restore.
    if (first_err.empty()) {
        WriteConfigBatch(kBackupSection, {{L"Disabled", L"0"}}, keys_to_clear);
        return true;
    }
    WriteConfigValue(kBackupSection, L"Disabled", L"0");
    err = first_err;
    return false;
}

}  // namespace badomen
