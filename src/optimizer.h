#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace badomen {

// Native, streaming, O(1)-RAM replacement for HP OMEN Gaming Hub's System Optimizer
// (SystemCleanerLib + GameBoosterLib MemoryOptimizer).
// - Uses Win32 FindFirstFileExW (FindExInfoBasic + FIND_FIRST_EX_LARGE_FETCH) & \\?\ long paths
// - Never allocates per-file path lists or dumps .txt logs to Program Files
// - Never traverses symlinks / directory junctions (FILE_ATTRIBUTE_REPARSE_POINT)
// - Never touches browser passwords, cookies, history, Downloads, or MSI Package Cache
// - Fixes HP's 1,000,000x EmptyWorkingSet busy-spin bug on protected system processes

enum class CleanCategory : uint8_t {
    WinTemp = 0,        // User & Windows temp folders
    WinLogsUpdate = 1,  // Windows Update download cache, WER crash reports, logs
    HpJunk = 2,         // C:\hp\footprints, HP Optimizer dump files & OMEN Hub logs
    BrowserCache = 3,   // Chrome / Edge / Brave / Firefox cache only (safe: no logins/cookies)
    GameLaunchers = 4,  // Steam / Epic / Battle.net / EA / Origin / Discord caches
    ShaderCache = 5,    // DirectX / NVIDIA / AMD / Intel GPU shader caches (opt-in)
    RecycleBin = 6,     // Windows Recycle Bin via native SHQueryRecycleBinW / SHEmptyRecycleBinW (opt-in)
    Count = 7,
};

constexpr size_t kCleanCategoryCount = static_cast<size_t>(CleanCategory::Count);

// Default selection mask: safe temp/cache/log categories ON; ShaderCache & RecycleBin opt-in OFF.
constexpr uint32_t kDefaultCleanMask =
    (1u << static_cast<uint32_t>(CleanCategory::WinTemp)) |
    (1u << static_cast<uint32_t>(CleanCategory::WinLogsUpdate)) |
    (1u << static_cast<uint32_t>(CleanCategory::HpJunk)) |
    (1u << static_cast<uint32_t>(CleanCategory::BrowserCache)) |
    (1u << static_cast<uint32_t>(CleanCategory::GameLaunchers));

constexpr uint32_t kAllCleanMask = (1u << kCleanCategoryCount) - 1u;

struct CleanCategoryMeta {
    CleanCategory id = CleanCategory::WinTemp;
    const wchar_t* key = L"";
    const wchar_t* name = L"";
    const wchar_t* desc = L"";
    bool default_selected = true;
};

struct CleanCategoryResult {
    CleanCategory id = CleanCategory::WinTemp;
    bool scanned = false;
    uint64_t bytes = 0;
    uint64_t files = 0;
    uint64_t freed_bytes = 0;
    uint64_t deleted_files = 0;
    uint64_t skipped_files = 0;
    uint32_t elapsed_ms = 0;
};

struct OptimizerScanSummary {
    bool valid = false;
    std::array<CleanCategoryResult, kCleanCategoryCount> categories{};
    uint64_t total_bytes = 0;
    uint64_t total_files = 0;
    uint32_t elapsed_ms = 0;
};

struct OptimizerCleanSummary {
    bool valid = false;
    std::array<CleanCategoryResult, kCleanCategoryCount> categories{};
    uint64_t total_freed_bytes = 0;
    uint64_t total_deleted_files = 0;
    uint64_t total_skipped_files = 0;
    uint32_t elapsed_ms = 0;
};

struct RamBoostResult {
    bool ok = false;
    uint64_t avail_before_mb = 0;
    uint64_t avail_after_mb = 0;
    int64_t freed_mb = 0;
    uint32_t trimmed_procs = 0;
    uint32_t skipped_procs = 0;
    bool standby_purged = false;
    bool file_cache_flushed = false;
    uint32_t elapsed_ms = 0;
};

const CleanCategoryMeta& GetCleanCategoryMeta(CleanCategory cat);
bool ParseCleanCategoryKey(const std::wstring& text, CleanCategory& out);
std::wstring FormatBytesHuman(uint64_t bytes);

// Pure safety & helper primitives (unit-tested).
bool IsSafeCleanupRoot(const std::wstring& path);
bool IsProtectedProcessName(const std::wstring& exe_name);
std::vector<std::wstring> DeduplicatePaths(const std::vector<std::wstring>& paths);
std::vector<std::wstring> ResolveCategoryPaths(CleanCategory cat);

// Low-level streaming Win32 scan/clean helpers (safe against symlinks/junctions & long paths).
void ScanDirectoryFast(
    const std::wstring& dir_path,
    uint64_t& out_bytes,
    uint64_t& out_files,
    const std::atomic<bool>* cancel = nullptr);

void CleanDirectoryFast(
    const std::wstring& dir_path,
    uint64_t& out_freed_bytes,
    uint64_t& out_deleted_files,
    uint64_t& out_skipped_files,
    const std::atomic<bool>* cancel = nullptr);

// High-level scan, clean, and instant RAM/standby booster.
OptimizerScanSummary ScanOptimizerTargets(
    uint32_t category_mask = kAllCleanMask,
    const std::atomic<bool>* cancel = nullptr);

OptimizerCleanSummary CleanOptimizerTargets(
    uint32_t category_mask = kDefaultCleanMask,
    const std::atomic<bool>* cancel = nullptr);

RamBoostResult BoostMemoryFast(const std::wstring& protect_game_exe = L"");

}  // namespace badomen
