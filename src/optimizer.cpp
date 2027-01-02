#include "optimizer.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <unordered_set>

namespace badomen {

namespace {

using Clock = std::chrono::steady_clock;

std::wstring ToLowerW(std::wstring s) {
    for (wchar_t& ch : s) ch = static_cast<wchar_t>(towlower(ch));
    return s;
}

std::wstring TrimTrailingSlashes(std::wstring p) {
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) {
        p.pop_back();
    }
    return p;
}

std::wstring NormalizePath(std::wstring p) {
    for (wchar_t& ch : p) {
        if (ch == L'/') ch = L'\\';
    }
    while (p.size() >= 2) {
        size_t pos = p.find(L"\\\\", 2);
        if (pos == std::wstring::npos) break;
        p.erase(pos, 1);
    }
    return TrimTrailingSlashes(std::move(p));
}

std::wstring ToExtendedWin32Path(const std::wstring& path) {
    if (path.rfind(L"\\\\?\\", 0) == 0) return path;
    if (path.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + path.substr(2);
    return L"\\\\?\\" + path;
}

std::wstring GetEnvW(const wchar_t* name) {
    DWORD len = GetEnvironmentVariableW(name, nullptr, 0);
    if (len == 0 || len > 32768) return {};
    std::wstring buf(len, L'\0');
    DWORD got = GetEnvironmentVariableW(name, buf.data(), len);
    if (got == 0) return {};
    buf.resize(got);
    return NormalizePath(std::move(buf));
}

std::wstring GetKnownFolderW(int csidl) {
    wchar_t buf[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, csidl, nullptr, SHGFP_TYPE_CURRENT, buf))) {
        return NormalizePath(buf);
    }
    return {};
}

bool DirExistsFast(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD attr = GetFileAttributesW(ToExtendedWin32Path(path).c_str());
    return attr != INVALID_FILE_ATTRIBUTES &&
           (attr & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
           (attr & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
}

void AddIfDir(std::vector<std::wstring>& out, const std::wstring& path) {
    if (!path.empty() && DirExistsFast(path)) {
        out.push_back(NormalizePath(path));
    }
}

void AddMatchingSubdirs(
    std::vector<std::wstring>& out,
    const std::wstring& parent,
    const wchar_t* prefix_lower) {
    if (!DirExistsFast(parent)) return;
    std::wstring pat = ToExtendedWin32Path(parent) + L"\\*";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileExW(pat.c_str(), FindExInfoBasic, &fd,
                                FindExSearchLimitToDirectories, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) continue;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) continue;
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        std::wstring low = ToLowerW(fd.cFileName);
        if (!prefix_lower || prefix_lower[0] == L'\0' || low.rfind(prefix_lower, 0) == 0) {
            out.push_back(NormalizePath(parent + L"\\" + fd.cFileName));
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

void AddChromiumBrowserCaches(std::vector<std::wstring>& out, const std::wstring& user_data) {
    if (!DirExistsFast(user_data)) return;
    AddIfDir(out, user_data + L"\\Crashpad\\reports");
    AddIfDir(out, user_data + L"\\GrShaderCache");
    AddIfDir(out, user_data + L"\\ShaderCache");

    std::vector<std::wstring> profiles;
    AddIfDir(profiles, user_data + L"\\Default");
    AddIfDir(profiles, user_data + L"\\Guest Profile");
    AddMatchingSubdirs(profiles, user_data, L"profile ");

    static constexpr const wchar_t* kCacheSubdirs[] = {
        L"\\Cache",
        L"\\Code Cache",
        L"\\GPUCache",
        L"\\Media Cache",
        L"\\Service Worker\\CacheStorage",
    };
    for (const auto& prof : profiles) {
        for (const wchar_t* sub : kCacheSubdirs) {
            AddIfDir(out, prof + sub);
        }
    }
}

std::wstring ReadRegStringW(HKEY root, const wchar_t* subkey, const wchar_t* value_name) {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &hk) != ERROR_SUCCESS) return {};
    wchar_t buf[512]{};
    DWORD cb = sizeof(buf);
    DWORD type = 0;
    std::wstring res;
    if (RegQueryValueExW(hk, value_name, nullptr, &type, reinterpret_cast<BYTE*>(buf), &cb) == ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ) && cb >= sizeof(wchar_t)) {
        size_t chars = cb / sizeof(wchar_t);
        if (chars > 0 && buf[chars - 1] == L'\0') --chars;
        res.assign(buf, chars);
        if (type == REG_EXPAND_SZ && !res.empty()) {
            DWORD needed = ExpandEnvironmentStringsW(res.c_str(), nullptr, 0);
            if (needed > 1 && needed <= 32768) {
                std::wstring expanded(needed, L'\0');
                DWORD got = ExpandEnvironmentStringsW(res.c_str(), expanded.data(), needed);
                if (got > 1 && got <= needed) {
                    expanded.resize(got - 1);
                    res = std::move(expanded);
                }
            }
        }
    }
    RegCloseKey(hk);
    return NormalizePath(std::move(res));
}

bool PathOrPrefixMatch(const std::wstring& no_drive, const wchar_t* prefix) {
    size_t plen = wcslen(prefix);
    if (no_drive.size() < plen) return false;
    if (no_drive.compare(0, plen, prefix) != 0) return false;
    return no_drive.size() == plen || no_drive[plen] == L'\\';
}

bool EnableProcessPrivilege(const wchar_t* priv_name) {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) {
        return false;
    }
    TOKEN_PRIVILEGES tp{};
    bool ok = false;
    if (LookupPrivilegeValueW(nullptr, priv_name, &tp.Privileges[0].Luid)) {
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        AdjustTokenPrivileges(tok, FALSE, &tp, sizeof(tp), nullptr, nullptr);
        ok = (GetLastError() == ERROR_SUCCESS);
    }
    CloseHandle(tok);
    return ok;
}

using FnNtSetSystemInformation = LONG(NTAPI*)(int info_class, void* info, ULONG length);

struct SystemFileCacheInfo64 {
    size_t current_size;
    size_t peak_size;
    ULONG page_fault_count;
    size_t min_working_set;
    size_t max_working_set;
    size_t current_size_including_transition;
    size_t peak_size_including_transition;
    ULONG transition_repurpose_count;
    ULONG flags;
};

constexpr std::array<CleanCategoryMeta, kCleanCategoryCount> kCategoryMeta = {{
    {CleanCategory::WinTemp, L"wintemp", L"Windows & User Temp",
     L"User %TEMP%, Windows\\Temp & NetworkService temp files", true},
    {CleanCategory::WinLogsUpdate, L"winlogs", L"Windows Update & Logs",
     L"Update download cache, crash dumps & Windows error reports", true},
    {CleanCategory::HpJunk, L"hpjunk", L"HP & OMEN Junk / Logs",
     L"C:\\hp\\footprints, HP Optimizer dumps & OMEN Hub logs", true},
    {CleanCategory::BrowserCache, L"browsers", L"Browser Caches (Safe)",
     L"Chrome, Edge, Brave & Firefox caches (keeps logins & cookies)", true},
    {CleanCategory::GameLaunchers, L"launchers", L"Game Launcher Caches",
     L"Steam, Epic, Battle.net, EA/Origin & Discord web caches", true},
    {CleanCategory::ShaderCache, L"shaders", L"GPU Shader Caches",
     L"DirectX, NVIDIA & AMD shader caches (rebuilds on next launch)", false},
    {CleanCategory::RecycleBin, L"recycle", L"Recycle Bin",
     L"Permanently empty deleted items across all drives", false},
}};

}  // namespace

const CleanCategoryMeta& GetCleanCategoryMeta(CleanCategory cat) {
    size_t idx = static_cast<size_t>(cat);
    if (idx >= kCleanCategoryCount) idx = 0;
    return kCategoryMeta[idx];
}

bool ParseCleanCategoryKey(const std::wstring& text, CleanCategory& out) {
    std::wstring s = ToLowerW(text);
    for (const auto& m : kCategoryMeta) {
        if (s == m.key) {
            out = m.id;
            return true;
        }
    }
    if (s == L"temp") { out = CleanCategory::WinTemp; return true; }
    if (s == L"logs" || s == L"update") { out = CleanCategory::WinLogsUpdate; return true; }
    if (s == L"hp" || s == L"omen") { out = CleanCategory::HpJunk; return true; }
    if (s == L"browser" || s == L"chrome" || s == L"edge") { out = CleanCategory::BrowserCache; return true; }
    if (s == L"games" || s == L"steam" || s == L"epic") { out = CleanCategory::GameLaunchers; return true; }
    if (s == L"shader" || s == L"dx") { out = CleanCategory::ShaderCache; return true; }
    if (s == L"bin" || s == L"trash") { out = CleanCategory::RecycleBin; return true; }
    return false;
}

std::wstring FormatBytesHuman(uint64_t bytes) {
    wchar_t buf[48]{};
    constexpr double kKB = 1024.0;
    constexpr double kMB = 1024.0 * 1024.0;
    constexpr double kGB = 1024.0 * 1024.0 * 1024.0;
    if (bytes == 0) {
        return L"0 KB";
    } else if (bytes < 1024ULL) {
        return L"< 1 KB";
    } else if (bytes < 1024ULL * 1024ULL) {
        swprintf_s(buf, L"%.0f KB", static_cast<double>(bytes) / kKB);
    } else if (bytes < 1024ULL * 1024ULL * 1024ULL) {
        swprintf_s(buf, L"%.1f MB", static_cast<double>(bytes) / kMB);
    } else {
        swprintf_s(buf, L"%.2f GB", static_cast<double>(bytes) / kGB);
    }
    return buf;
}

bool IsSafeCleanupRoot(const std::wstring& path) {
    std::wstring p = ToLowerW(NormalizePath(path));
    if (p.size() < 5) return false;  // Rejects "", "C:\", "C:\a"
    if (p[0] < L'a' || p[0] > L'z' || p[1] != L':' || p[2] != L'\\') return false;
    if (p.find(L"..") != std::wstring::npos) return false;

    std::wstring no_drive = p.substr(2);  // begins with '\'

    // Split into path segments and reject '.', empty segments, or trailing spaces/dots (Win32 alias bypass).
    std::vector<std::wstring> segs;
    size_t pos = 1;
    while (pos < no_drive.size()) {
        size_t slash = no_drive.find(L'\\', pos);
        std::wstring seg = (slash == std::wstring::npos)
                               ? no_drive.substr(pos)
                               : no_drive.substr(pos, slash - pos);
        if (seg.empty() || seg == L"." || seg == L"..") return false;
        if (seg.back() == L' ' || seg.back() == L'.') return false;
        segs.push_back(std::move(seg));
        if (slash == std::wstring::npos) break;
        pos = slash + 1;
    }
    if (segs.empty()) return false;

    // Require at least depth 2 after "X:\" (e.g. C:\hp\footprints), except explicit X:\temp or X:\tmp.
    if (segs.size() < 2 && segs[0] != L"temp" && segs[0] != L"tmp") {
        return false;
    }

    // Forbidden exact top-level OS / program directories.
    static constexpr const wchar_t* kForbiddenExact[] = {
        L"\\windows",
        L"\\program files",
        L"\\program files (x86)",
        L"\\programdata",
        L"\\users",
        L"\\perflogs",
    };
    for (const wchar_t* f : kForbiddenExact) {
        if (no_drive == f) return false;
    }

    // Forbidden OS / system directory trees (neither the folder nor any child may be cleaned).
    static constexpr const wchar_t* kForbiddenSubtrees[] = {
        L"\\windows\\system32",
        L"\\windows\\syswow64",
        L"\\windows\\winsxs",
        L"\\windows\\boot",
        L"\\windows\\fonts",
        L"\\windows\\servicing",
        L"\\windows\\inf",
        L"\\windows\\drivers",
        L"\\recovery",
        L"\\efi",
        L"\\boot",
        L"\\$recycle.bin",
        L"\\system volume information",
    };
    for (const wchar_t* tree : kForbiddenSubtrees) {
        if (PathOrPrefixMatch(no_drive, tree)) return false;
    }

    // Protect user profile roots and personal data folders (Documents, Desktop, Downloads, etc.).
    if (segs[0] == L"users") {
        if (segs.size() < 3) return false;  // Rejects C:\Users\<name>
        static constexpr const wchar_t* kProtectedUserSubtrees[] = {
            L"desktop",
            L"documents",
            L"downloads",
            L"pictures",
            L"videos",
            L"music",
            L"favorites",
            L"links",
            L"contacts",
            L"searches",
            L"saved games",
            L"onedrive",
            L".ssh",
            L".gnupg",
        };
        for (const wchar_t* udir : kProtectedUserSubtrees) {
            if (segs[2] == udir) return false;
        }
        if (segs[2] == L"appdata") {
            if (segs.size() <= 3) return false;  // Rejects C:\Users\<name>\AppData
            if (segs.size() == 4 &&
                (segs[3] == L"local" || segs[3] == L"roaming" || segs[3] == L"locallow")) {
                return false;
            }
            // Never clean Windows Web Account Manager (WAM) SSO token store.
            if (segs.size() >= 6 && segs[3] == L"local" &&
                segs[4] == L"microsoft" && segs[5] == L"tokenbroker") {
                return false;
            }
        }
    }
    return true;
}

bool IsProtectedProcessName(const std::wstring& exe_name) {
    std::wstring low = ToLowerW(exe_name);
    static constexpr const wchar_t* kProtected[] = {
        L"system",
        L"registry",
        L"memory compression",
        L"smss.exe",
        L"csrss.exe",
        L"wininit.exe",
        L"services.exe",
        L"lsass.exe",
        L"winlogon.exe",
        L"fontdrvhost.exe",
        L"dwm.exe",
        L"audiodg.exe",
        L"sihost.exe",
        L"msmpeng.exe",
        L"nissrv.exe",
        L"securityhealthservice.exe",
        L"nvdisplay.container.exe",
        L"badomen-gui.exe",
        L"badomen.exe",
    };
    for (const wchar_t* p : kProtected) {
        if (low == p) return true;
    }
    return false;
}

std::vector<std::wstring> DeduplicatePaths(const std::vector<std::wstring>& paths) {
    std::vector<std::wstring> unique;
    std::vector<std::wstring> unique_low;
    std::unordered_set<std::wstring> seen;
    unique.reserve(paths.size());
    unique_low.reserve(paths.size());
    for (const auto& raw : paths) {
        std::wstring norm = NormalizePath(raw);
        if (norm.empty()) continue;
        std::wstring key = ToLowerW(norm);
        if (seen.insert(key).second) {
            unique.push_back(std::move(norm));
            unique_low.push_back(std::move(key));
        }
    }

    // Drop nested child directories when a parent directory is already present (avoids double-counting).
    std::vector<std::wstring> out;
    out.reserve(unique.size());
    for (size_t i = 0; i < unique.size(); ++i) {
        bool nested = false;
        for (size_t j = 0; j < unique.size(); ++j) {
            if (i == j) continue;
            const std::wstring& parent = unique_low[j];
            const std::wstring& child = unique_low[i];
            if (child.size() > parent.size() &&
                child.compare(0, parent.size(), parent) == 0 &&
                child[parent.size()] == L'\\') {
                nested = true;
                break;
            }
        }
        if (!nested) {
            out.push_back(std::move(unique[i]));
        }
    }
    return out;
}

std::vector<std::wstring> ResolveCategoryPaths(CleanCategory cat) {
    std::vector<std::wstring> dirs;
    const std::wstring local_app = GetKnownFolderW(CSIDL_LOCAL_APPDATA);
    const std::wstring roam_app = GetKnownFolderW(CSIDL_APPDATA);
    const std::wstring prog_data = GetKnownFolderW(CSIDL_COMMON_APPDATA);
    const std::wstring windir = GetKnownFolderW(CSIDL_WINDOWS);
    const std::wstring sys_drive = (windir.size() >= 2 && windir[1] == L':') ? windir.substr(0, 2) : L"C:";

    switch (cat) {
        case CleanCategory::WinTemp:
            AddIfDir(dirs, GetEnvW(L"TEMP"));
            AddIfDir(dirs, GetEnvW(L"TMP"));
            if (!local_app.empty()) AddIfDir(dirs, local_app + L"\\Temp");
            if (!windir.empty()) {
                AddIfDir(dirs, windir + L"\\Temp");
                AddIfDir(dirs, windir + L"\\ServiceProfiles\\NetworkService\\AppData\\Local\\Temp");
            }
            break;

        case CleanCategory::WinLogsUpdate:
            if (!windir.empty()) {
                AddIfDir(dirs, windir + L"\\SoftwareDistribution\\Download");
                // Target safe leaf log folders only (never prune ACL-protected CBS/DISM/MeasuredBoot).
                AddIfDir(dirs, windir + L"\\Logs\\WindowsUpdate");
                AddIfDir(dirs, windir + L"\\Logs\\MoSetup");
                AddIfDir(dirs, windir + L"\\Minidump");
            }
            if (!prog_data.empty()) {
                // Target WER leaf queues/archives so the WER root folder structure & ACLs stay intact.
                AddIfDir(dirs, prog_data + L"\\Microsoft\\Windows\\WER\\ReportArchive");
                AddIfDir(dirs, prog_data + L"\\Microsoft\\Windows\\WER\\ReportQueue");
                AddIfDir(dirs, prog_data + L"\\Microsoft\\Windows\\WER\\Temp");
            }
            if (!local_app.empty()) {
                AddIfDir(dirs, local_app + L"\\Microsoft\\Windows\\WER\\ReportArchive");
                AddIfDir(dirs, local_app + L"\\Microsoft\\Windows\\WER\\ReportQueue");
                AddIfDir(dirs, local_app + L"\\Microsoft\\Windows\\WER\\Temp");
                AddIfDir(dirs, local_app + L"\\CrashDumps");
            }
            break;

        case CleanCategory::HpJunk:
            AddIfDir(dirs, sys_drive + L"\\hp\\footprints");
            if (!prog_data.empty()) {
                AddIfDir(dirs, prog_data + L"\\HP\\SystemOptimizerResult");
                AddIfDir(dirs, prog_data + L"\\HP\\OMEN Gaming Hub\\Logs");
            }
            if (!local_app.empty()) {
                AddIfDir(dirs, local_app + L"\\HP\\OMEN Command Center\\Logs");
            }
            break;

        case CleanCategory::BrowserCache:
            if (!local_app.empty()) {
                AddChromiumBrowserCaches(dirs, local_app + L"\\Google\\Chrome\\User Data");
                AddChromiumBrowserCaches(dirs, local_app + L"\\Microsoft\\Edge\\User Data");
                AddChromiumBrowserCaches(dirs, local_app + L"\\BraveSoftware\\Brave-Browser\\User Data");

                std::vector<std::wstring> ff_profs;
                AddMatchingSubdirs(ff_profs, local_app + L"\\Mozilla\\Firefox\\Profiles", L"");
                for (const auto& p : ff_profs) {
                    AddIfDir(dirs, p + L"\\cache2");
                    AddIfDir(dirs, p + L"\\jumpListCache");
                    AddIfDir(dirs, p + L"\\thumbnails");
                    AddIfDir(dirs, p + L"\\startupCache");
                }
            }
            break;

        case CleanCategory::GameLaunchers: {
            // Steam: safe caches & logs only (never steamapps\downloading so active downloads stay intact).
            std::wstring steam = ReadRegStringW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
            if (steam.empty()) {
                std::wstring pf86 = GetKnownFolderW(CSIDL_PROGRAM_FILESX86);
                steam = (!pf86.empty() ? pf86 : (sys_drive + L"\\Program Files (x86)")) + L"\\Steam";
            }
            bool valid_steam = DirExistsFast(steam) &&
                               (DirExistsFast(steam + L"\\steamapps") ||
                                GetFileAttributesW(ToExtendedWin32Path(steam + L"\\steam.exe").c_str()) != INVALID_FILE_ATTRIBUTES);
            if (valid_steam) {
                AddIfDir(dirs, steam + L"\\steamapps\\temp");
                AddIfDir(dirs, steam + L"\\steamapps\\workshop\\temp");
                AddIfDir(dirs, steam + L"\\appcache\\httpcache");
                AddIfDir(dirs, steam + L"\\logs");
                AddIfDir(dirs, steam + L"\\dumps");
            }
            if (!local_app.empty()) {
                std::wstring epic_saved = local_app + L"\\EpicGamesLauncher\\Saved";
                AddIfDir(dirs, epic_saved + L"\\Logs");
                AddMatchingSubdirs(dirs, epic_saved, L"webcache");

                AddIfDir(dirs, local_app + L"\\Battle.net\\Cache");
                AddIfDir(dirs, local_app + L"\\Battle.net\\BrowserCache\\GPUCache");
                AddIfDir(dirs, local_app + L"\\Electronic Arts\\EA Desktop\\Logs");
                AddIfDir(dirs, local_app + L"\\EADesktop\\cache");
            }
            if (!prog_data.empty()) {
                AddIfDir(dirs, prog_data + L"\\Battle.net\\Agent\\Logs");
                AddIfDir(dirs, prog_data + L"\\Origin\\Logs");
                AddIfDir(dirs, prog_data + L"\\Origin\\DownloadCache");
            }
            if (!roam_app.empty()) {
                AddIfDir(dirs, roam_app + L"\\discord\\Cache");
                AddIfDir(dirs, roam_app + L"\\discord\\Code Cache");
                AddIfDir(dirs, roam_app + L"\\discord\\GPUCache");
            }
            break;
        }

        case CleanCategory::ShaderCache:
            if (!local_app.empty()) {
                AddIfDir(dirs, local_app + L"\\D3DSCache");
                AddIfDir(dirs, local_app + L"\\NVIDIA\\DXCache");
                AddIfDir(dirs, local_app + L"\\NVIDIA\\GLCache");
                AddIfDir(dirs, local_app + L"\\AMD\\DxCache");
                AddIfDir(dirs, local_app + L"\\AMD\\GLCache");
                AddIfDir(dirs, local_app + L"\\Intel\\ShaderCache");
            }
            break;

        case CleanCategory::RecycleBin:
        default:
            break;
    }

    std::vector<std::wstring> safe;
    for (const auto& d : DeduplicatePaths(dirs)) {
        if (IsSafeCleanupRoot(d)) {
            safe.push_back(d);
        }
    }
    return safe;
}

void ScanDirectoryFast(
    const std::wstring& dir_path,
    uint64_t& out_bytes,
    uint64_t& out_files,
    const std::atomic<bool>* cancel) {
    if (!IsSafeCleanupRoot(dir_path)) return;

    std::wstring root_ext = ToExtendedWin32Path(NormalizePath(dir_path));
    DWORD root_attr = GetFileAttributesW(root_ext.c_str());
    if (root_attr == INVALID_FILE_ATTRIBUTES ||
        (root_attr & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
        (root_attr & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        return;
    }

    std::vector<std::wstring> stack;
    stack.reserve(32);
    stack.push_back(std::move(root_ext));

    std::wstring pat;
    pat.reserve(512);
    WIN32_FIND_DATAW fd{};
    while (!stack.empty()) {
        if (cancel && cancel->load(std::memory_order_relaxed)) return;
        std::wstring cur = std::move(stack.back());
        stack.pop_back();

        pat.assign(cur);
        pat.append(L"\\*");
        HANDLE h = FindFirstFileExW(pat.c_str(), FindExInfoBasic, &fd,
                                    FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) continue;

        do {
            if (cancel && cancel->load(std::memory_order_relaxed)) {
                FindClose(h);
                return;
            }
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) continue;

            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
                stack.push_back(cur + L"\\" + fd.cFileName);
            } else {
                uint64_t sz = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
                out_bytes += sz;
                ++out_files;
            }
        } while (FindNextFileW(h, &fd));

        FindClose(h);
    }
}

void CleanDirectoryFast(
    const std::wstring& dir_path,
    uint64_t& out_freed_bytes,
    uint64_t& out_deleted_files,
    uint64_t& out_skipped_files,
    const std::atomic<bool>* cancel) {
    if (!IsSafeCleanupRoot(dir_path)) return;

    std::wstring root_ext = ToExtendedWin32Path(NormalizePath(dir_path));
    DWORD root_attr = GetFileAttributesW(root_ext.c_str());
    if (root_attr == INVALID_FILE_ATTRIBUTES ||
        (root_attr & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
        (root_attr & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        return;
    }

    // Post-order iterative DFS: prunes each subdirectory immediately once its children finish,
    // keeping peak memory O(max_depth) instead of O(total_directories), with zero per-file heap allocs.
    struct DirFrame {
        std::wstring path;
        bool is_root = false;
        bool expanded = false;
    };
    std::vector<DirFrame> stack;
    stack.reserve(32);
    stack.push_back({std::move(root_ext), true, false});

    std::wstring scratch;
    scratch.reserve(512);
    WIN32_FIND_DATAW fd{};

    while (!stack.empty()) {
        if (cancel && cancel->load(std::memory_order_relaxed)) return;

        if (stack.back().expanded) {
            if (!stack.back().is_root) {
                RemoveDirectoryW(stack.back().path.c_str());
            }
            stack.pop_back();
            continue;
        }

        stack.back().expanded = true;
        std::wstring cur = stack.back().path;

        scratch.assign(cur);
        scratch.append(L"\\*");
        HANDLE h = FindFirstFileExW(scratch.c_str(), FindExInfoBasic, &fd,
                                    FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) continue;

        do {
            if (cancel && cancel->load(std::memory_order_relaxed)) {
                FindClose(h);
                return;
            }
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) continue;

            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
                stack.push_back({cur + L"\\" + fd.cFileName, false, false});
            } else {
                scratch.assign(cur);
                scratch.push_back(L'\\');
                scratch.append(fd.cFileName);
                uint64_t sz = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
                BOOL ok = DeleteFileW(scratch.c_str());
                if (!ok && GetLastError() == ERROR_ACCESS_DENIED &&
                    (fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0) {
                    DWORD stripped = fd.dwFileAttributes & ~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY);
                    if (stripped == 0) stripped = FILE_ATTRIBUTE_NORMAL;
                    if (SetFileAttributesW(scratch.c_str(), stripped)) {
                        ok = DeleteFileW(scratch.c_str());
                        if (!ok) {
                            SetFileAttributesW(scratch.c_str(), fd.dwFileAttributes);
                        }
                    }
                }
                if (ok) {
                    out_freed_bytes += sz;
                    ++out_deleted_files;
                } else {
                    ++out_skipped_files;
                }
            }
        } while (FindNextFileW(h, &fd));

        FindClose(h);
    }
}

OptimizerScanSummary ScanOptimizerTargets(
    uint32_t category_mask,
    const std::atomic<bool>* cancel) {
    auto t0 = Clock::now();
    OptimizerScanSummary sum{};

    for (size_t i = 0; i < kCleanCategoryCount; ++i) {
        auto cat = static_cast<CleanCategory>(i);
        auto& cr = sum.categories[i];
        cr.id = cat;
        if ((category_mask & (1u << i)) == 0) continue;
        if (cancel && cancel->load(std::memory_order_relaxed)) break;

        auto ct0 = Clock::now();
        cr.scanned = true;
        if (cat == CleanCategory::RecycleBin) {
            SHQUERYRBINFO rb{};
            rb.cbSize = sizeof(rb);
            if (SUCCEEDED(SHQueryRecycleBinW(nullptr, &rb))) {
                cr.bytes = static_cast<uint64_t>(std::max<int64_t>(0, rb.i64Size));
                cr.files = static_cast<uint64_t>(std::max<int64_t>(0, rb.i64NumItems));
            }
        } else {
            auto dirs = ResolveCategoryPaths(cat);
            for (const auto& d : dirs) {
                if (cancel && cancel->load(std::memory_order_relaxed)) break;
                ScanDirectoryFast(d, cr.bytes, cr.files, cancel);
            }
        }
        cr.elapsed_ms = static_cast<uint32_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - ct0).count());
        sum.total_bytes += cr.bytes;
        sum.total_files += cr.files;
    }

    sum.valid = !(cancel && cancel->load(std::memory_order_relaxed));
    sum.elapsed_ms = static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count());
    return sum;
}

OptimizerCleanSummary CleanOptimizerTargets(
    uint32_t category_mask,
    const std::atomic<bool>* cancel) {
    auto t0 = Clock::now();
    OptimizerCleanSummary sum{};

    for (size_t i = 0; i < kCleanCategoryCount; ++i) {
        auto cat = static_cast<CleanCategory>(i);
        auto& cr = sum.categories[i];
        cr.id = cat;
        if ((category_mask & (1u << i)) == 0) continue;
        if (cancel && cancel->load(std::memory_order_relaxed)) break;

        auto ct0 = Clock::now();
        cr.scanned = true;
        if (cat == CleanCategory::RecycleBin) {
            SHQUERYRBINFO before{};
            before.cbSize = sizeof(before);
            uint64_t b_bytes = 0, b_items = 0;
            if (SUCCEEDED(SHQueryRecycleBinW(nullptr, &before))) {
                b_bytes = static_cast<uint64_t>(std::max<int64_t>(0, before.i64Size));
                b_items = static_cast<uint64_t>(std::max<int64_t>(0, before.i64NumItems));
            }
            if (b_items > 0 || b_bytes > 0) {
                HRESULT hr = SHEmptyRecycleBinW(
                    nullptr, nullptr, SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);
                if (SUCCEEDED(hr)) {
                    cr.freed_bytes = b_bytes;
                    cr.deleted_files = b_items;
                }
            }
        } else {
            auto dirs = ResolveCategoryPaths(cat);
            for (const auto& d : dirs) {
                if (cancel && cancel->load(std::memory_order_relaxed)) break;
                CleanDirectoryFast(d, cr.freed_bytes, cr.deleted_files, cr.skipped_files, cancel);
            }
        }
        cr.elapsed_ms = static_cast<uint32_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - ct0).count());
        sum.total_freed_bytes += cr.freed_bytes;
        sum.total_deleted_files += cr.deleted_files;
        sum.total_skipped_files += cr.skipped_files;
    }

    sum.valid = !(cancel && cancel->load(std::memory_order_relaxed));
    sum.elapsed_ms = static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count());
    return sum;
}

RamBoostResult BoostMemoryFast(const std::wstring& protect_game_exe) {
    auto t0 = Clock::now();
    RamBoostResult res{};

    MEMORYSTATUSEX mem_before{};
    mem_before.dwLength = sizeof(mem_before);
    if (GlobalMemoryStatusEx(&mem_before)) {
        res.avail_before_mb = mem_before.ullAvailPhys / (1024ULL * 1024ULL);
    }

    // 1. Flush OS System File Cache & Purge Standby List (matches HP MemoryOptimizer, Admin only).
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    auto fn_nt_set = ntdll
                         ? reinterpret_cast<FnNtSetSystemInformation>(
                               GetProcAddress(ntdll, "NtSetSystemInformation"))
                         : nullptr;
    if (fn_nt_set) {
        if (EnableProcessPrivilege(L"SeIncreaseQuotaPrivilege")) {
            SystemFileCacheInfo64 sci{};
            sci.min_working_set = static_cast<size_t>(-1);
            sci.max_working_set = static_cast<size_t>(-1);
            constexpr int kSystemFileCacheInformation = 21;
            if (fn_nt_set(kSystemFileCacheInformation, &sci, sizeof(sci)) == 0) {
                res.file_cache_flushed = true;
            }
        }
        if (EnableProcessPrivilege(L"SeProfileSingleProcessPrivilege")) {
            constexpr int kSystemMemoryListInformation = 80;
            uint32_t cmd = 4;  // MemoryPurgeStandbyList
            if (fn_nt_set(kSystemMemoryListInformation, &cmd, sizeof(cmd)) == 0) {
                res.standby_purged = true;
            }
        }
    }

    // 2. Single-pass working-set trim across non-protected background processes
    //    (fixes HP's 1,000,000-iteration spin bug when EmptyWorkingSet fails!).
    DWORD self_pid = GetCurrentProcessId();
    DWORD fg_pid = 0;
    if (HWND fg = GetForegroundWindow()) {
        GetWindowThreadProcessId(fg, &fg_pid);
    }
    std::wstring game_low = ToLowerW(protect_game_exe);

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do {
                if (pe.th32ProcessID <= 4 || pe.th32ProcessID == self_pid || pe.th32ProcessID == fg_pid) {
                    ++res.skipped_procs;
                    continue;
                }
                if (IsProtectedProcessName(pe.szExeFile)) {
                    ++res.skipped_procs;
                    continue;
                }
                if (!game_low.empty() && ToLowerW(pe.szExeFile) == game_low) {
                    ++res.skipped_procs;
                    continue;
                }
                HANDLE hp = OpenProcess(PROCESS_SET_QUOTA | PROCESS_QUERY_LIMITED_INFORMATION,
                                        FALSE, pe.th32ProcessID);
                if (!hp) {
                    ++res.skipped_procs;
                    continue;
                }
                if (EmptyWorkingSet(hp)) {
                    ++res.trimmed_procs;
                } else {
                    ++res.skipped_procs;
                }
                CloseHandle(hp);
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }

    // Also trim our own transient working set gently.
    EmptyWorkingSet(GetCurrentProcess());

    MEMORYSTATUSEX mem_after{};
    mem_after.dwLength = sizeof(mem_after);
    if (GlobalMemoryStatusEx(&mem_after)) {
        res.avail_after_mb = mem_after.ullAvailPhys / (1024ULL * 1024ULL);
        res.freed_mb = static_cast<int64_t>(res.avail_after_mb) - static_cast<int64_t>(res.avail_before_mb);
        res.ok = true;
    }

    res.elapsed_ms = static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count());
    return res;
}

}  // namespace badomen
