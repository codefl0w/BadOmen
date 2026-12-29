#pragma once

#include <string>
#include <vector>

namespace badomen {

// Snapshot of the official HP OMEN Gaming Hub background footprint.
struct OfficialHubStatus {
    bool disabled_by_badomen = false;
    int running_processes = 0;
    bool omencap_service_exists = false;
    bool omencap_service_running = false;
    bool omencap_service_disabled = false;
    int enabled_tasks = 0;
    int disabled_tasks = 0;
    std::vector<std::wstring> running_proc_names;
    std::vector<std::wstring> task_names;

    bool IsEffectivelyDisabled() const {
        return running_processes == 0 &&
               (!omencap_service_exists || (omencap_service_disabled && !omencap_service_running)) &&
               enabled_tasks == 0;
    }
};

// Queries live running OMEN Gaming Hub processes, HPOmenCap service, and OMEN scheduled tasks.
// Works without Administrator privileges (read-only).
OfficialHubStatus QueryOfficialHubStatus();

// Cleanly disables official OMEN Gaming Hub background components (service, scheduled tasks,
// UWP startup state, and running background processes) so they stop intercepting the OMEN Key
// and Fn+P. Saves exact pre-disable state to %APPDATA%\BadOmen\config.ini for full reversal.
// Requires Administrator privileges.
bool DisableOfficialOmenHub(std::wstring& err);

// Cleanly restores official OMEN Gaming Hub service, scheduled tasks, and startup state
// from the saved backup (zero files deleted, fully reversible).
// Requires Administrator privileges.
bool RestoreOfficialOmenHub(std::wstring& err);

}  // namespace badomen
