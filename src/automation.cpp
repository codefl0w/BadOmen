#include "automation.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cwchar>
#include <cwctype>

namespace badomen {

namespace {

std::wstring ToLowerTrim(std::wstring s) {
    while (!s.empty() && std::iswspace(s.front())) s.erase(s.begin());
    while (!s.empty() && std::iswspace(s.back())) s.pop_back();
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return s;
}

std::wstring ExtractBaseName(const std::wstring& path) {
    std::wstring clean = path;
    while (!clean.empty() && (std::iswspace(clean.front()) || clean.front() == L'"' || clean.front() == L'\'')) {
        clean.erase(clean.begin());
    }
    while (!clean.empty() && (std::iswspace(clean.back()) || clean.back() == L'"' || clean.back() == L'\'')) {
        clean.pop_back();
    }
    size_t pos = clean.find_last_of(L"\\/");
    std::wstring base = (pos == std::wstring::npos) ? clean : clean.substr(pos + 1);
    while (!base.empty() && (std::iswspace(base.front()) || base.front() == L'"' || base.front() == L'\'')) {
        base.erase(base.begin());
    }
    while (!base.empty() && (std::iswspace(base.back()) || base.back() == L'"' || base.back() == L'\'')) {
        base.pop_back();
    }
    return base;
}

bool ContainsHz(const std::vector<uint32_t>& list, uint32_t hz) {
    return std::find(list.begin(), list.end(), hz) != list.end();
}

}  // namespace

std::vector<std::wstring> ParseExeWatchList(const std::wstring& csv) {
    std::vector<std::wstring> out;
    size_t start = 0;
    while (start < csv.size()) {
        size_t sep = csv.find_first_of(L",;", start);
        std::wstring tok = (sep == std::wstring::npos) ? csv.substr(start) : csv.substr(start, sep - start);
        tok = ToLowerTrim(ExtractBaseName(tok));
        if (!tok.empty()) {
            if (std::find(out.begin(), out.end(), tok) == out.end()) {
                out.push_back(std::move(tok));
            }
        }
        if (sep == std::wstring::npos) break;
        start = sep + 1;
    }
    return out;
}

bool AddExeToWatchList(std::wstring& csv, const std::wstring& exe_or_path) {
    std::wstring base = ExtractBaseName(exe_or_path);
    if (base.empty()) return false;
    std::wstring low = ToLowerTrim(base);
    auto existing = ParseExeWatchList(csv);
    if (std::find(existing.begin(), existing.end(), low) != existing.end()) {
        return false;
    }
    while (!csv.empty() && std::iswspace(csv.back())) csv.pop_back();
    if (!csv.empty() && csv.back() != L',' && csv.back() != L';') csv += L",";
    csv += base;
    return true;
}

std::wstring FindRunningWatchedGame(const std::vector<std::wstring>& lowercase_exes) {
    if (lowercase_exes.empty()) return L"";

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return L"";

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    std::wstring matched;
    if (Process32FirstW(snap, &pe)) {
        do {
            for (const auto& target : lowercase_exes) {
                if (_wcsicmp(pe.szExeFile, target.c_str()) == 0) {
                    matched = pe.szExeFile;
                    break;
                }
            }
            if (!matched.empty()) break;
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return matched;
}

uint32_t ResolveBatteryRefreshHz(const std::vector<uint32_t>& supported_hz, uint32_t preferred_hz) {
    if (supported_hz.empty()) return 0;
    if (preferred_hz > 0 && ContainsHz(supported_hz, preferred_hz)) return preferred_hz;

    // Prefer lowest refresh rate >= 60 Hz (avoids sluggish 48 Hz panels if 60 Hz exists).
    uint32_t best_ge60 = 0;
    uint32_t lowest = supported_hz[0];
    for (uint32_t hz : supported_hz) {
        if (hz < lowest) lowest = hz;
        if (hz >= 60 && (best_ge60 == 0 || hz < best_ge60)) {
            best_ge60 = hz;
        }
    }
    return best_ge60 > 0 ? best_ge60 : lowest;
}

uint32_t ResolveAcRefreshHz(const std::vector<uint32_t>& supported_hz, uint32_t preferred_hz, uint32_t saved_ac_hz) {
    if (supported_hz.empty()) return 0;
    if (preferred_hz > 0 && ContainsHz(supported_hz, preferred_hz)) return preferred_hz;
    if (saved_ac_hz > 0 && ContainsHz(supported_hz, saved_ac_hz)) return saved_ac_hz;
    return *std::max_element(supported_hz.begin(), supported_hz.end());
}

void AutomationEngine::Reset() {
    initialized_ = false;
    last_on_ac_ = true;
    battery_eco_active_ = false;
    user_overrode_battery_eco_ = false;
    user_overrode_battery_hz_ = false;
    saved_ac_profile_ = ThermalProfile::Balanced;
    saved_ac_hz_ = 0;
    game_boost_active_ = false;
    pre_boost_profile_ = ThermalProfile::Balanced;
    active_boost_profile_ = ThermalProfile::Unknown;
    active_game_exe_.clear();
}

void AutomationEngine::NotifyUserProfile(ThermalProfile prof, bool on_ac_power) {
    if (prof == ThermalProfile::Unknown) return;
    if (on_ac_power) {
        if (!game_boost_active_) {
            saved_ac_profile_ = prof;
        }
        battery_eco_active_ = false;
        user_overrode_battery_eco_ = false;
    } else if (prof != ThermalProfile::Eco) {
        // User explicitly overrode Eco while on battery.
        battery_eco_active_ = false;
        user_overrode_battery_eco_ = true;
    } else {
        user_overrode_battery_eco_ = false;
    }
}

void AutomationEngine::NotifyUserHz(uint32_t hz, bool on_ac_power) {
    if (hz == 0) return;
    if (on_ac_power) {
        saved_ac_hz_ = hz;
        user_overrode_battery_hz_ = false;
    } else {
        user_overrode_battery_hz_ = true;
    }
}

AutomationActions AutomationEngine::Evaluate(const AutomationConfig& cfg, const AutomationInputs& in) {
    AutomationActions act{};

    auto format_battery_reason = [&](const wchar_t* prefix) {
        if (act.change_hz && act.change_profile) {
            act.reason = std::wstring(prefix) + L": switched to " +
                         std::wstring(ThermalProfileName(act.target_profile)) + L" + " +
                         std::to_wstring(act.target_hz) + L" Hz.";
        } else if (act.change_profile) {
            act.reason = std::wstring(prefix) + L": switched to " +
                         std::wstring(ThermalProfileName(act.target_profile)) + L" profile.";
        } else if (act.change_hz) {
            act.reason = std::wstring(prefix) + L": switched display to " +
                         std::to_wstring(act.target_hz) + L" Hz.";
        }
    };

    if (!initialized_) {
        initialized_ = true;
        last_on_ac_ = in.on_ac_power;
        if (in.on_ac_power) {
            if (in.current_profile != ThermalProfile::Unknown) saved_ac_profile_ = in.current_profile;
            if (in.current_hz > 0) saved_ac_hz_ = in.current_hz;
        } else {
            // Started directly on battery: enforce battery policies if enabled.
            if (cfg.auto_hz_on_battery && !in.supported_hz.empty()) {
                uint32_t dc_hz = ResolveBatteryRefreshHz(in.supported_hz, cfg.battery_refresh_hz);
                if (dc_hz > 0 && dc_hz != in.current_hz) {
                    act.change_hz = true;
                    act.target_hz = dc_hz;
                }
            }
            if (cfg.auto_eco_on_battery && in.bios_ready) {
                battery_eco_active_ = true;
                if (in.current_profile != ThermalProfile::Eco) {
                    act.change_profile = true;
                    act.target_profile = ThermalProfile::Eco;
                }
            }
            format_battery_reason(L"Battery detected");
            return act;
        }
    }

    // 1. Handle AC <-> Battery power transitions.
    if (in.on_ac_power != last_on_ac_) {
        last_on_ac_ = in.on_ac_power;
        user_overrode_battery_eco_ = false;
        user_overrode_battery_hz_ = false;

        if (!in.on_ac_power) {
            // Switched from AC to Battery.
            if (in.current_hz > 0) saved_ac_hz_ = in.current_hz;
            if (!game_boost_active_ && in.current_profile != ThermalProfile::Unknown) {
                saved_ac_profile_ = in.current_profile;
            }
            // Cancel any active game boost on battery so we never hold Unleashed/Performance on DC.
            const bool was_game_boost = game_boost_active_;
            ThermalProfile restore_from_boost =
                (pre_boost_profile_ != ThermalProfile::Unknown) ? pre_boost_profile_ : saved_ac_profile_;
            if (restore_from_boost == ThermalProfile::Unknown) restore_from_boost = ThermalProfile::Balanced;
            game_boost_active_ = false;
            active_boost_profile_ = ThermalProfile::Unknown;
            active_game_exe_.clear();

            if (cfg.auto_hz_on_battery && !in.supported_hz.empty()) {
                uint32_t dc_hz = ResolveBatteryRefreshHz(in.supported_hz, cfg.battery_refresh_hz);
                if (dc_hz > 0 && dc_hz != in.current_hz) {
                    act.change_hz = true;
                    act.target_hz = dc_hz;
                }
            }
            if (cfg.auto_eco_on_battery && in.bios_ready) {
                battery_eco_active_ = true;
                if (in.current_profile != ThermalProfile::Eco) {
                    act.change_profile = true;
                    act.target_profile = ThermalProfile::Eco;
                }
            } else if (was_game_boost && in.bios_ready && restore_from_boost != in.current_profile) {
                act.change_profile = true;
                act.target_profile = restore_from_boost;
            }
            format_battery_reason(L"Battery mode");
            return act;
        } else {
            // Plugged back into AC power.
            if (cfg.auto_hz_on_battery && !in.supported_hz.empty()) {
                uint32_t ac_hz = ResolveAcRefreshHz(in.supported_hz, cfg.ac_refresh_hz, saved_ac_hz_);
                if (ac_hz > 0 && ac_hz != in.current_hz) {
                    act.change_hz = true;
                    act.target_hz = ac_hz;
                }
            }
            const bool was_battery_eco = battery_eco_active_;
            battery_eco_active_ = false;
            if (was_battery_eco && cfg.auto_eco_on_battery && in.bios_ready) {
                ThermalProfile restore = saved_ac_profile_;
                if (restore == ThermalProfile::Unknown || restore == ThermalProfile::Eco) {
                    restore = ThermalProfile::Balanced;
                }
                if (cfg.game_boost_enabled && !in.running_game_exe.empty()) {
                    game_boost_active_ = true;
                    pre_boost_profile_ = restore;
                    active_boost_profile_ = cfg.game_boost_profile;
                    active_game_exe_ = in.running_game_exe;
                    restore = cfg.game_boost_profile;
                }
                if (restore != in.current_profile) {
                    act.change_profile = true;
                    act.target_profile = restore;
                }
            } else if (cfg.game_boost_enabled && in.bios_ready &&
                       !in.running_game_exe.empty() && !game_boost_active_) {
                game_boost_active_ = true;
                active_game_exe_ = in.running_game_exe;
                active_boost_profile_ = cfg.game_boost_profile;
                pre_boost_profile_ = (in.current_profile != ThermalProfile::Unknown)
                                         ? in.current_profile
                                         : saved_ac_profile_;
                if (in.current_profile != cfg.game_boost_profile) {
                    act.change_profile = true;
                    act.target_profile = cfg.game_boost_profile;
                }
            }
            if (act.change_hz && act.change_profile) {
                act.reason = L"AC connected: restored " + std::wstring(ThermalProfileName(act.target_profile)) +
                             L" + " + std::to_wstring(act.target_hz) + L" Hz.";
            } else if (act.change_profile) {
                act.reason = L"AC connected: restored " + std::wstring(ThermalProfileName(act.target_profile)) + L".";
            } else if (act.change_hz) {
                act.reason = L"AC connected: restored display to " + std::to_wstring(act.target_hz) + L" Hz.";
            }
            return act;
        }
    }

    // 2. Steady-state on battery: enforce newly enabled battery policies without fighting manual overrides.
    if (!in.on_ac_power) {
        if (game_boost_active_) {
            game_boost_active_ = false;
            active_boost_profile_ = ThermalProfile::Unknown;
            active_game_exe_.clear();
        }
        if (cfg.auto_hz_on_battery && !user_overrode_battery_hz_ && !in.supported_hz.empty()) {
            uint32_t dc_hz = ResolveBatteryRefreshHz(in.supported_hz, cfg.battery_refresh_hz);
            if (dc_hz > 0 && dc_hz != in.current_hz) {
                act.change_hz = true;
                act.target_hz = dc_hz;
            }
        }
        if (cfg.auto_eco_on_battery && in.bios_ready && !user_overrode_battery_eco_) {
            battery_eco_active_ = true;
            if (in.current_profile != ThermalProfile::Eco) {
                act.change_profile = true;
                act.target_profile = ThermalProfile::Eco;
            }
        }
        format_battery_reason(L"Battery mode");
        return act;
    }

    // 3. Game Auto-Boost (active on AC power when enabled).
    if (!cfg.game_boost_enabled) {
        if (game_boost_active_) {
            game_boost_active_ = false;
            active_boost_profile_ = ThermalProfile::Unknown;
            active_game_exe_.clear();
            if (in.bios_ready && pre_boost_profile_ != in.current_profile &&
                pre_boost_profile_ != ThermalProfile::Unknown) {
                act.change_profile = true;
                act.target_profile = pre_boost_profile_;
                act.reason = L"Game Boost disabled: restored " +
                             std::wstring(ThermalProfileName(pre_boost_profile_)) + L".";
            }
        }
        return act;
    }

    if (!in.running_game_exe.empty()) {
        if (!game_boost_active_) {
            if (!in.bios_ready) return act;
            game_boost_active_ = true;
            active_game_exe_ = in.running_game_exe;
            active_boost_profile_ = cfg.game_boost_profile;
            pre_boost_profile_ = (in.current_profile != ThermalProfile::Unknown)
                                     ? in.current_profile
                                     : saved_ac_profile_;
            if (in.current_profile != cfg.game_boost_profile) {
                act.change_profile = true;
                act.target_profile = cfg.game_boost_profile;
                act.reason = L"Game Boost (" + active_game_exe_ + L"): switched to " +
                             std::wstring(ThermalProfileName(cfg.game_boost_profile)) + L".";
            }
        } else {
            active_game_exe_ = in.running_game_exe;
            if (in.bios_ready && cfg.game_boost_profile != active_boost_profile_) {
                active_boost_profile_ = cfg.game_boost_profile;
                if (in.current_profile != cfg.game_boost_profile) {
                    act.change_profile = true;
                    act.target_profile = cfg.game_boost_profile;
                    act.reason = L"Game Boost (" + active_game_exe_ + L"): switched to " +
                                 std::wstring(ThermalProfileName(cfg.game_boost_profile)) + L".";
                }
            }
        }
    } else if (game_boost_active_) {
        std::wstring ended = active_game_exe_;
        game_boost_active_ = false;
        active_boost_profile_ = ThermalProfile::Unknown;
        active_game_exe_.clear();
        if (in.bios_ready && pre_boost_profile_ != ThermalProfile::Unknown &&
            pre_boost_profile_ != in.current_profile) {
            act.change_profile = true;
            act.target_profile = pre_boost_profile_;
            act.reason = L"Game exited (" + ended + L"): restored " +
                         std::wstring(ThermalProfileName(pre_boost_profile_)) + L".";
        }
    }

    return act;
}

}  // namespace badomen
