#pragma once

#include "omen_hw.h"

#include <cstdint>
#include <string>
#include <vector>

namespace badomen {

struct AutomationConfig {
    bool auto_hz_on_battery = false;
    uint32_t ac_refresh_hz = 0;       // 0 = auto (saved AC Hz or highest supported)
    uint32_t battery_refresh_hz = 0;  // 0 = auto (lowest supported >= 60 Hz)

    bool auto_eco_on_battery = false;

    bool game_boost_enabled = false;
    ThermalProfile game_boost_profile = ThermalProfile::Performance;
    std::wstring game_boost_exes =
        L"Cyberpunk2077.exe,cs2.exe,VALORANT-Win64-Shipping.exe,eldenring.exe,"
        L"r5apex.exe,witcher3.exe,ForzaHorizon5.exe,GTA5.exe";
};

struct AutomationInputs {
    bool on_ac_power = true;
    uint32_t current_hz = 0;
    std::vector<uint32_t> supported_hz;
    ThermalProfile current_profile = ThermalProfile::Balanced;
    bool bios_ready = false;
    std::wstring running_game_exe;  // empty if no watched game running
};

struct AutomationActions {
    bool change_hz = false;
    uint32_t target_hz = 0;

    bool change_profile = false;
    ThermalProfile target_profile = ThermalProfile::Balanced;

    std::wstring reason;
};

// Parses comma/semicolon-separated exe list into trimmed lowercase entries.
std::vector<std::wstring> ParseExeWatchList(const std::wstring& csv);

// Appends a filename (extracts basename from full path if needed) if not already present.
bool AddExeToWatchList(std::wstring& csv, const std::wstring& exe_or_path);

// Scans running Windows processes via CreateToolhelp32Snapshot (zero hooks, anti-cheat safe).
// Returns the first matched exe name (display casing from process) or empty string if none.
std::wstring FindRunningWatchedGame(const std::vector<std::wstring>& lowercase_exes);

// Picks the ideal battery Hz (explicit preference if supported, else lowest >= 60 Hz)
// and AC Hz (explicit preference -> saved AC Hz -> highest supported).
uint32_t ResolveBatteryRefreshHz(const std::vector<uint32_t>& supported_hz, uint32_t preferred_hz);
uint32_t ResolveAcRefreshHz(const std::vector<uint32_t>& supported_hz, uint32_t preferred_hz, uint32_t saved_ac_hz);

// Pure deterministic state machine driving AC/Battery Hz, Battery Eco, and Game Auto-Boost.
class AutomationEngine {
public:
    void Reset();

    // Call whenever user manually selects a profile or Hz so restore targets stay accurate.
    void NotifyUserProfile(ThermalProfile prof, bool on_ac_power);
    void NotifyUserHz(uint32_t hz, bool on_ac_power);

    // Evaluates current system state and returns any actions to apply.
    AutomationActions Evaluate(const AutomationConfig& cfg, const AutomationInputs& in);

    bool IsGameBoostActive() const { return game_boost_active_; }
    bool IsBatteryEcoActive() const { return battery_eco_active_; }
    const std::wstring& ActiveGameExe() const { return active_game_exe_; }
    ThermalProfile SavedAcProfile() const { return saved_ac_profile_; }
    uint32_t SavedAcHz() const { return saved_ac_hz_; }

private:
    bool initialized_ = false;
    bool last_on_ac_ = true;

    bool battery_eco_active_ = false;
    bool user_overrode_battery_eco_ = false;
    bool user_overrode_battery_hz_ = false;
    ThermalProfile saved_ac_profile_ = ThermalProfile::Balanced;
    uint32_t saved_ac_hz_ = 0;

    bool game_boost_active_ = false;
    ThermalProfile pre_boost_profile_ = ThermalProfile::Balanced;
    ThermalProfile active_boost_profile_ = ThermalProfile::Unknown;
    std::wstring active_game_exe_;
};

}  // namespace badomen
