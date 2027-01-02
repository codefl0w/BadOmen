#pragma once

#include <string>
#include <vector>

namespace badomen {

// Snapshot of the official HP OMEN Gaming Hub & companion HP services footprint.
struct OfficialHubStatus {
    bool disabled_by_badomen = false;
    int running_processes = 0;
    int total_hp_services = 0;
    int running_hp_services = 0;
    int enabled_hp_services = 0;
    int disabled_hp_services = 0;
    int enabled_tasks = 0;
    int disabled_tasks = 0;
    bool uwp_bg_active = false;
    std::vector<std::wstring> running_proc_names;
    std::vector<std::wstring> active_service_names;
    std::vector<std::wstring> installed_service_names;
    std::vector<std::wstring> task_names;

    bool IsEffectivelyDisabled() const {
        return running_processes == 0 &&
               running_hp_services == 0 &&
               enabled_hp_services == 0 &&
               enabled_tasks == 0 &&
               !uwp_bg_active;
    }
};

// Pure classifiers for HP/OMEN services, processes, scheduled tasks, and UWP packages (unit-tested).
bool IsTargetHpServiceName(const std::wstring& svc_name);
bool IsTargetHpProcessName(const std::wstring& exe_name);
bool IsTargetOmenTaskName(const std::wstring& task_name);
bool IsTargetHpUwpPackage(const std::wstring& pkg_family_name);

// Returns true if the user has enabled "Disable Official OMEN Hub & HP Services" in config.ini.
bool IsOfficialHubDisabledInConfig();

// Queries live running HP/OMEN processes, all HP HSA/Analytics/OMEN services, OMEN scheduled tasks,
// and UWP background/startup permissions. Works without Administrator privileges (read-only).
OfficialHubStatus QueryOfficialHubStatus();

// Cleanly disables official OMEN Gaming Hub & HP companion services (HPOmenCap, HP Insights Analytics,
// HP AppHelper/SysInfo/Network/Diags HSA services, OMEN scheduled tasks, UWP StartupTask &
// BackgroundAccessApplications permissions, and running processes). Saves exact pre-disable state
// to %APPDATA%\BadOmen\config.ini for full reversal. Requires Administrator privileges.
bool DisableOfficialOmenHub(std::wstring& err);

// Fast, idempotent boot/startup enforcement when the user has already disabled the official Hub.
// Disables/stops any HP service, OMEN task, UWP background permission, or HP/OMEN process that
// Windows Update, Microsoft Store, or logon triggers resurrected, without overwriting saved backups.
// Sets out_took_action = true if anything was found active and stopped/disabled.
bool EnforceOfficialOmenHubDisabled(bool& out_took_action, std::wstring& err);

// Cleanly restores all backed-up HP services, scheduled tasks, and UWP startup/background permissions
// from the saved backup (zero files deleted, fully reversible). Requires Administrator privileges.
bool RestoreOfficialOmenHub(std::wstring& err);

}  // namespace badomen
