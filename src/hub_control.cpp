#include "hub_control.h"
#include "config.h"
#include "wmi_bios.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cwctype>
#include <sstream>

namespace badomen {

namespace {

constexpr const wchar_t* kBackupSection = L"OfficialHubBackup";
constexpr const wchar_t* kOmenCapService = L"HPOmenCap";
constexpr const wchar_t* kUwpStartupRegKey =
    L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\"
    L"AppModel\\SystemAppData\\AD2F1837.OMENCommandCenter_v10z8vjag6ke6\\OmenBackground";

const wchar_t* const kOmenProcessNames[] = {
    L"OmenCommandCenterBackground.exe",
    L"OmenBGMonitor.exe",
    L"OmenInstallMonitor.exe",
    L"OverlayHelper.exe",
    L"OMENOverlay.exe",
    L"OMENOverlayLauncher.exe",
    L"OMENKeyboardRemapLauncher.exe",
    L"OMENKeyboardRemapper.exe",
    L"OmenCommandCenter.exe",
};

const wchar_t* const kOmenTaskPrefixes[] = {
    L"OmenInstallMonitor",
    L"OmenOverlay",
    L"KeyboardRemap",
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

bool IsOmenTaskName(const std::wstring& name) {
    std::wstring clean = name;
    while (!clean.empty() && clean.front() == L'\\') clean.erase(clean.begin());
    for (const wchar_t* pfx : kOmenTaskPrefixes) {
        if (StartsWithCaseInsensitive(clean, pfx)) return true;
    }
    return false;
}

bool IsOmenProcessName(const std::wstring& exe_name) {
    std::wstring lo = ToLower(exe_name);
    for (const wchar_t* target : kOmenProcessNames) {
        if (lo == ToLower(target)) return true;
    }
    return false;
}

bool RunCaptureHidden(const std::wstring& cmdline, std::string& out_stdout, DWORD& out_rc) {
    out_stdout.clear();
    out_rc = 1;

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (!CreatePipe(&read_pipe, &write_pipe, &sa, 0)) return false;
    SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = write_pipe;
    si.hStdError = write_pipe;

    std::wstring mut = cmdline;
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(nullptr, mut.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(write_pipe);
    if (!ok) {
        CloseHandle(read_pipe);
        return false;
    }

    char buf[4096];
    DWORD bytes = 0;
    while (ReadFile(read_pipe, buf, sizeof(buf), &bytes, nullptr) && bytes > 0) {
        out_stdout.append(buf, bytes);
    }
    CloseHandle(read_pipe);

    WaitForSingleObject(pi.hProcess, 8000);
    GetExitCodeProcess(pi.hProcess, &out_rc);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return true;
}

std::wstring AnsiToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_ACP, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_ACP, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

struct TaskEntry {
    std::wstring name;
    bool disabled = false;
};

// Parses CSV lines from `schtasks.exe /Query /FO CSV /NH` -> "TaskName","NextRun","Status"
std::vector<TaskEntry> EnumerateOmenScheduledTasks() {
    std::vector<TaskEntry> tasks;
    std::string raw;
    DWORD rc = 1;
    if (!RunCaptureHidden(L"schtasks.exe /Query /FO CSV /NH", raw, rc) || rc != 0) {
        return tasks;
    }

    std::wstring text = AnsiToWide(raw);
    std::wistringstream iss(text);
    std::wstring line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        if (line.size() < 5 || line[0] != L'"') continue;

        // Parse 3 quoted CSV fields: "name","next","status"
        std::vector<std::wstring> cols;
        size_t pos = 0;
        while (pos < line.size()) {
            if (line[pos] == L'"') {
                size_t end = line.find(L'"', pos + 1);
                if (end == std::wstring::npos) break;
                cols.push_back(line.substr(pos + 1, end - pos - 1));
                pos = end + 1;
                if (pos < line.size() && line[pos] == L',') ++pos;
            } else {
                size_t comma = line.find(L',', pos);
                if (comma == std::wstring::npos) {
                    cols.push_back(line.substr(pos));
                    break;
                }
                cols.push_back(line.substr(pos, comma - pos));
                pos = comma + 1;
            }
        }
        if (cols.size() >= 3 && IsOmenTaskName(cols[0])) {
            TaskEntry te{};
            te.name = cols[0];
            while (!te.name.empty() && te.name.front() == L'\\') te.name.erase(te.name.begin());
            std::wstring st = ToLower(cols[2]);
            // Matches English "Disabled" and localized disabled strings (e.g. Turkish "Devre Dışı")
            te.disabled = (st.find(L"disab") != std::wstring::npos ||
                           st.find(L"devre") != std::wstring::npos ||
                           st.find(L"deaktiv") != std::wstring::npos ||
                           st.find(L"deshabil") != std::wstring::npos);
            // Deduplicate multi-trigger rows returned by schtasks
            bool dup = false;
            for (const auto& ex : tasks) {
                if (ToLower(ex.name) == ToLower(te.name)) { dup = true; break; }
            }
            if (!dup) tasks.push_back(std::move(te));
        }
    }
    return tasks;
}

bool RunSchtasksAction(const std::wstring& task_name, const wchar_t* flag) {
    std::string out;
    DWORD rc = 1;
    std::wstring cmd = std::wstring(L"schtasks.exe /Change /TN \"") + task_name + L"\" " + flag;
    return RunCaptureHidden(cmd, out, rc) && rc == 0;
}

void RunSchtasksStart(const std::wstring& task_name) {
    std::string out;
    DWORD rc = 1;
    std::wstring cmd = std::wstring(L"schtasks.exe /Run /TN \"") + task_name + L"\"";
    RunCaptureHidden(cmd, out, rc);
}

void QueryServiceInfo(
    const wchar_t* svc_name,
    bool& out_exists,
    bool& out_running,
    bool& out_disabled,
    DWORD& out_start_type) {
    out_exists = false;
    out_running = false;
    out_disabled = false;
    out_start_type = SERVICE_AUTO_START;

    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return;
    SC_HANDLE svc = OpenServiceW(scm, svc_name, SERVICE_QUERY_STATUS | SERVICE_QUERY_CONFIG);
    if (svc) {
        out_exists = true;
        SERVICE_STATUS_PROCESS ssp{};
        DWORD needed = 0;
        if (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO,
                                 reinterpret_cast<LPBYTE>(&ssp), sizeof(ssp), &needed)) {
            out_running = (ssp.dwCurrentState == SERVICE_RUNNING ||
                           ssp.dwCurrentState == SERVICE_START_PENDING);
        }
        QueryServiceConfigW(svc, nullptr, 0, &needed);
        if (needed > 0) {
            std::vector<BYTE> buf(needed);
            auto* cfg = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buf.data());
            if (QueryServiceConfigW(svc, cfg, needed, &needed)) {
                out_start_type = cfg->dwStartType;
                out_disabled = (cfg->dwStartType == SERVICE_DISABLED);
            }
        }
        CloseServiceHandle(svc);
    }
    CloseServiceHandle(scm);
}

bool SetServiceState(const wchar_t* svc_name, DWORD start_type, bool should_run, std::wstring& err) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) {
        err = L"Failed to open Service Control Manager.";
        return false;
    }
    SC_HANDLE svc = OpenServiceW(scm, svc_name,
                                 SERVICE_CHANGE_CONFIG | SERVICE_START | SERVICE_STOP | SERVICE_QUERY_STATUS);
    if (!svc) {
        DWORD le = GetLastError();
        CloseServiceHandle(scm);
        if (le == ERROR_SERVICE_DOES_NOT_EXIST) return true;  // Not installed on this machine
        err = L"Failed to open service " + std::wstring(svc_name) + L" (error " + std::to_wstring(le) + L").";
        return false;
    }

    if (!ChangeServiceConfigW(svc, SERVICE_NO_CHANGE, start_type, SERVICE_NO_CHANGE,
                              nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr)) {
        DWORD le = GetLastError();
        CloseServiceHandle(svc);
        CloseServiceHandle(scm);
        err = L"ChangeServiceConfigW failed for " + std::wstring(svc_name) + L" (error " + std::to_wstring(le) + L").";
        return false;
    }

    if (!should_run) {
        SERVICE_STATUS ss{};
        ControlService(svc, SERVICE_CONTROL_STOP, &ss);
        for (int i = 0; i < 25; ++i) {
            SERVICE_STATUS_PROCESS ssp{};
            DWORD needed = 0;
            if (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO,
                                     reinterpret_cast<LPBYTE>(&ssp), sizeof(ssp), &needed)) {
                if (ssp.dwCurrentState == SERVICE_STOPPED) break;
            }
            Sleep(120);
        }
    } else {
        StartServiceW(svc, 0, nullptr);
    }

    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return true;
}

void TerminateOmenProcesses() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (IsOmenProcessName(pe.szExeFile)) {
                HANDLE hp = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
                if (hp) {
                    TerminateProcess(hp, 0);
                    CloseHandle(hp);
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

bool ReadUwpStartupState(DWORD& out_state) {
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kUwpStartupRegKey, 0, KEY_QUERY_VALUE, &hkey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD val = 0;
    DWORD sz = sizeof(val);
    DWORD type = 0;
    bool ok = (RegQueryValueExW(hkey, L"State", nullptr, &type, reinterpret_cast<LPBYTE>(&val), &sz) == ERROR_SUCCESS &&
               type == REG_DWORD);
    RegCloseKey(hkey);
    if (ok) out_state = val;
    return ok;
}

void WriteUwpStartupState(DWORD state) {
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kUwpStartupRegKey, 0, KEY_SET_VALUE, &hkey) == ERROR_SUCCESS) {
        RegSetValueExW(hkey, L"State", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&state), sizeof(state));
        RegCloseKey(hkey);
    }
}

}  // namespace

OfficialHubStatus QueryOfficialHubStatus() {
    OfficialHubStatus st{};
    std::wstring ini = GetConfigFilePath();
    st.disabled_by_badomen = GetPrivateProfileIntW(kBackupSection, L"Disabled", 0, ini.c_str()) != 0;

    // 1. Scan running OMEN Hub processes
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do {
                if (IsOmenProcessName(pe.szExeFile)) {
                    ++st.running_processes;
                    st.running_proc_names.push_back(pe.szExeFile);
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }

    // 2. Check HPOmenCap service
    DWORD start_type = SERVICE_AUTO_START;
    QueryServiceInfo(kOmenCapService, st.omencap_service_exists,
                     st.omencap_service_running, st.omencap_service_disabled, start_type);

    // 3. Check OMEN scheduled tasks
    auto tasks = EnumerateOmenScheduledTasks();
    for (const auto& t : tasks) {
        st.task_names.push_back(t.name);
        if (t.disabled) ++st.disabled_tasks;
        else ++st.enabled_tasks;
    }

    return st;
}

bool DisableOfficialOmenHub(std::wstring& err) {
    if (!IsProcessElevated()) {
        err = L"Administrator privileges are required to disable official OMEN Gaming Hub services & tasks.";
        return false;
    }

    std::wstring ini = GetConfigFilePath();

    // 1. Backup & disable enabled OMEN scheduled tasks
    auto tasks = EnumerateOmenScheduledTasks();
    std::wstring saved_tasks;
    for (const auto& t : tasks) {
        if (!t.disabled) {
            if (RunSchtasksAction(t.name, L"/DISABLE")) {
                if (!saved_tasks.empty()) saved_tasks += L"|";
                saved_tasks += t.name;
            }
        }
    }
    if (!saved_tasks.empty()) {
        WritePrivateProfileStringW(kBackupSection, L"DisabledTasks", saved_tasks.c_str(), ini.c_str());
    }

    // 2. Backup & disable HPOmenCap service
    bool svc_exists = false, svc_run = false, svc_dis = false;
    DWORD orig_start = SERVICE_AUTO_START;
    QueryServiceInfo(kOmenCapService, svc_exists, svc_run, svc_dis, orig_start);
    if (svc_exists) {
        if (!svc_dis) {
            std::wstring s = std::to_wstring(orig_start);
            WritePrivateProfileStringW(kBackupSection, L"HPOmenCapStartType", s.c_str(), ini.c_str());
        }
        if (!SetServiceState(kOmenCapService, SERVICE_DISABLED, false, err)) {
            return false;
        }
    }

    // 3. Backup & disable UWP OmenBackground StartupTask
    DWORD uwp_state = 0;
    if (ReadUwpStartupState(uwp_state)) {
        if (GetPrivateProfileIntW(kBackupSection, L"HasUwpStartupState", 0, ini.c_str()) == 0) {
            std::wstring s = std::to_wstring(uwp_state);
            WritePrivateProfileStringW(kBackupSection, L"UwpStartupState", s.c_str(), ini.c_str());
            WritePrivateProfileStringW(kBackupSection, L"HasUwpStartupState", L"1", ini.c_str());
        }
        WriteUwpStartupState(1 /* DisabledByUser */);
    }

    // 4. Stop running OMEN Hub background processes cleanly
    TerminateOmenProcesses();

    WritePrivateProfileStringW(kBackupSection, L"Disabled", L"1", ini.c_str());
    return true;
}

bool RestoreOfficialOmenHub(std::wstring& err) {
    if (!IsProcessElevated()) {
        err = L"Administrator privileges are required to restore official OMEN Gaming Hub services & tasks.";
        return false;
    }

    std::wstring ini = GetConfigFilePath();

    // 1. Restore HPOmenCap service start type and start it
    DWORD orig_start = static_cast<DWORD>(
        GetPrivateProfileIntW(kBackupSection, L"HPOmenCapStartType", SERVICE_AUTO_START, ini.c_str()));
    if (orig_start == SERVICE_DISABLED) orig_start = SERVICE_AUTO_START;
    if (!SetServiceState(kOmenCapService, orig_start, true, err)) {
        return false;
    }

    // 2. Re-enable saved tasks (plus any disabled OMEN tasks as safety net)
    std::vector<std::wstring> to_enable;
    wchar_t buf[2048]{};
    GetPrivateProfileStringW(kBackupSection, L"DisabledTasks", L"", buf, 2048, ini.c_str());
    std::wistringstream iss(buf);
    std::wstring item;
    while (std::getline(iss, item, L'|')) {
        if (!item.empty()) to_enable.push_back(item);
    }
    if (to_enable.empty()) {
        for (const auto& t : EnumerateOmenScheduledTasks()) {
            if (t.disabled) to_enable.push_back(t.name);
        }
    }
    for (const auto& name : to_enable) {
        RunSchtasksAction(name, L"/ENABLE");
        // Immediately resume primary logon helper tasks so official Hub works right away
        if (name.find(L"CustomEvent") == std::wstring::npos) {
            RunSchtasksStart(name);
        }
    }

    // 3. Restore UWP OmenBackground StartupTask state
    if (GetPrivateProfileIntW(kBackupSection, L"HasUwpStartupState", 0, ini.c_str()) != 0) {
        DWORD orig_uwp = static_cast<DWORD>(
            GetPrivateProfileIntW(kBackupSection, L"UwpStartupState", 0, ini.c_str()));
        WriteUwpStartupState(orig_uwp);
    }

    WritePrivateProfileStringW(kBackupSection, L"Disabled", L"0", ini.c_str());
    WritePrivateProfileStringW(kBackupSection, L"DisabledTasks", L"", ini.c_str());
    return true;
}

}  // namespace badomen

