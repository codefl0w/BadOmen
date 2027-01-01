// Love and be loved
// Smile and make others smile
// Laugh and make others laugh
// Let yourself live, be not stuck on the past
// Let time heal you
// Do not cry
// But if you feel like so
// You know I'll be there
// Let this be my last kiss
// For you'll always be 
// My honey, my everything

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "automation.h"
#include "config.h"
#include "d2d_ui.h"
#include "fan_curve.h"
#include "hid_lighting.h"
#include "hub_control.h"
#include "monitor_ddc.h"
#include "nvapi_ctrl.h"
#include "omen_hw.h"
#include "power_governor.h"
#include "rgb_anim.h"
#include "telemetry.h"
#include "version.h"
#include "wmi_bios.h"

#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <psapi.h>
#include <shellapi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace badomen;

constexpr const wchar_t* kWindowClass = L"BadOmenMainWindow";
constexpr const wchar_t* kOsdWindowClass = L"BadOmenOsdWindow";
constexpr const wchar_t* kHudWindowClass = L"BadOmenHudWindow";
constexpr const wchar_t* kMutexName = L"Local\\BadOmenGuiSingleInstance";

constexpr UINT_PTR kTimerOsdTick = 5;

constexpr UINT WM_TRAYICON = WM_APP + 1;
constexpr UINT WM_APP_RESTORE = WM_APP + 2;
constexpr UINT WM_APP_FNP_OSD = WM_APP + 3;
constexpr UINT WM_APP_HW_UPDATE = WM_APP + 4;
constexpr UINT WM_APP_ANIM_FRAME = WM_APP + 5;
constexpr UINT WM_APP_BIOS_EVENT = WM_APP + 6;
constexpr UINT WM_APP_GPU_RESULT = WM_APP + 7;
constexpr UINT WM_APP_TOGGLE_HUD = WM_APP + 8;
constexpr UINT kTrayIconId = 1;

constexpr float kOsdWidthDip = 620.0f;
constexpr float kOsdHeightDip = 138.0f;
constexpr ULONGLONG kOsdFirstShowMs = 2400;
constexpr ULONGLONG kOsdCycleCommitMs = 1800;

struct ProfileSlot {
    ThermalProfile profile = ThermalProfile::Balanced;
    const wchar_t* name = L"Balanced";
    const wchar_t* sub = L"Adaptive curve";
    const wchar_t* osd_tag = L"Daily adaptive";
    uint32_t accent_hex = palette::kCyan;
};

enum HitId : int {
    ID_NONE = 0,

    // Sidebar (8 pages)
    ID_NAV_DASHBOARD = 100,
    ID_NAV_PERF = 101,
    ID_NAV_LIGHTING = 102,
    ID_NAV_AUTOMATION = 103,
    ID_NAV_DEVICE = 104,
    ID_NAV_GPU = 105,
    ID_NAV_SETTINGS = 106,
    ID_NAV_ABOUT = 107,
    ID_BTN_ELEVATE = 110,
    ID_BTN_HIDE_TRAY = 111,
    ID_BTN_REFRESH = 112,
    ID_BTN_DASH_HUD = 120,

    // Performance, Fans & Custom Curve
    ID_PERF_SLOT_BASE = 200,  // 200..203
    ID_TOGGLE_SYNC_POWER = 205,
    ID_FAN_AUTO = 210,
    ID_FAN_MAX = 211,
    ID_SLIDER_FAN = 212,
    ID_BTN_PREVIEW_OSD = 213,
    ID_FAN_CURVE = 214,
    ID_CURVE_PRESET_BASE = 215,  // 215..217 (Quiet, Balanced, Aggressive)
    ID_GPUPWR_MIN = 220,
    ID_GPUPWR_MED = 221,
    ID_GPUPWR_MAX = 222,
    ID_HZ_BASE = 230,          // 230..237
    ID_CURVE_PT_BASE = 240,    // 240..244 (5 draggable points)
    ID_PERF_SUBTAB_0 = 250,
    ID_PERF_SUBTAB_1 = 251,
    ID_SLIDER_PL1 = 252,
    ID_SLIDER_PL2 = 253,
    ID_SLIDER_PL4 = 254,
    ID_SLIDER_ICC = 255,
    ID_BTN_PWR_APPLY = 256,
    ID_BTN_PWR_RESET = 257,
    ID_BTN_CLEANCREEK = 258,
    ID_TOGGLE_ADAPTIVE_PWR = 259,
    ID_SLIDER_SURF_TEMP = 260,
    ID_SLIDER_BATT_DRAIN = 261,
    ID_BTN_LLC_DEC = 262,
    ID_BTN_LLC_INC = 263,

    // Lighting & Animations
    ID_KB_ZONE_BASE = 300,      // 300..303
    ID_SWATCH_ZONE_BASE = 310,  // 310..313
    ID_TOGGLE_BACKLIGHT = 320,
    ID_SLIDER_BRIGHT = 321,
    ID_TOGGLE_IDLE_BL = 322,
    ID_ANIM_BASE = 330,         // 330..338
    ID_SLIDER_SPEED = 340,
    ID_BTN_REVERSE = 341,
    ID_PRESET_BASE = 350,       // 350..355
    ID_DASH_LIGHTING_CUSTOM = 360,

    // GPU MUX & Settings
    ID_GPU_HYBRID = 400,
    ID_GPU_DISCRETE = 401,
    ID_GPU_OPTIMUS = 402,
    ID_GPU_UMA = 403,
    ID_BTN_GPU_APPLY = 410,
    ID_TOGGLE_ECO_FPS_CAP = 411,
    ID_SLIDER_GPU_CORE = 412,
    ID_SLIDER_GPU_MEM = 413,
    ID_BTN_GPU_OC_APPLY = 414,
    ID_BTN_GPU_OC_BOOST = 415,
    ID_BTN_GPU_OC_RESET = 416,
    ID_TOGGLE_AUTOSTART = 420,
    ID_TOGGLE_CLOSE_TRAY = 421,
    ID_TOGGLE_START_MIN = 422,
    ID_TOGGLE_TRANSLUCENT = 423,
    ID_TOGGLE_DISABLE_HUB = 424,
    ID_BTN_HUB_RECHECK = 425,
    ID_BTN_QUIT_APP = 426,

    // Automation & Floating Vitals HUD
    ID_TOGGLE_AUTO_HZ = 440,
    ID_TOGGLE_AUTO_ECO = 441,
    ID_TOGGLE_GAME_BOOST = 442,
    ID_BOOST_PERF = 443,
    ID_BOOST_UNLEASHED = 444,
    ID_BTN_ADD_GAME_EXE = 445,
    ID_BTN_RESET_GAME_EXES = 446,
    ID_TOGGLE_VITALS_HUD = 450,
    ID_HUD_CORNER_BASE = 451,  // 451..454

    // Displays & External Monitor DDC/CI
    ID_DISP_SUBTAB_0 = 460,
    ID_DISP_SUBTAB_1 = 461,
    ID_BTN_MON_SCAN = 462,
    ID_MON_SELECT_BASE = 465,  // 465..468
    ID_SLIDER_MON_BRIGHT = 470,
    ID_SLIDER_MON_CONTRAST = 471,
    ID_MON_PRESET_BASE = 475,  // 475..479
    ID_MON_INPUT_BASE = 480,   // 480..484

    // About tab links & version easter egg
    ID_ABOUT_VERSION = 500,
    ID_ABOUT_WEBSITE = 501,
    ID_ABOUT_GITHUB = 502,
    ID_ABOUT_TWITTER = 503,
    ID_ABOUT_TELEGRAM = 504,
    ID_ABOUT_EMAIL = 505,
    ID_ABOUT_DONATE = 506,

    // Floating Fn+P OSD tiles
    ID_OSD_SLOT_BASE = 600,  // 600..603
};

enum TrayMenuId : UINT {
    IDM_TRAY_OPEN = 5001,
    IDM_TRAY_FNP_OSD = 5002,
    IDM_TRAY_HUD_TOGGLE = 5003,
    IDM_TRAY_PERF_SLOT_BASE = 5010,  // 5010..5013
    IDM_TRAY_FAN_AUTO = 5020,
    IDM_TRAY_FAN_MAX = 5021,
    IDM_TRAY_FAN_CURVE = 5022,
    IDM_TRAY_RGB_BL_OFF = 5029,
    IDM_TRAY_RGB_ANIM_BASE = 5030,   // 5030..5038
    IDM_TRAY_HZ_BASE = 5050,         // 5050..5059
    IDM_TRAY_AUTOSTART = 5080,
    IDM_TRAY_ELEVATE = 5081,
    IDM_TRAY_QUIT = 5099,
};

enum class HwCmdKind {
    RefreshAll,
    RefreshHubStatus,
    RefreshBacklight,
    ApplyProfile,
    SetFanAuto,
    ToggleMaxFan,
    SetManualFan,
    EnableFanCurve,
    UpdateFanCurve,
    UpdateAutomationConfig,
    PowerSourceChanged,
    SystemResumed,
    DisplayChanged,
    NotifyUserHz,
    ApplyBiosPowerLimits,
    ResetBiosPowerLimits,
    UpdateAdaptivePowerConfig,
    SetLoadLine,
    RefreshNvApi,
    ToggleEcoFpsCap,
    ApplyGpuClocks,
    StartCleanCreek,
    StopCleanCreek,
    ScanMonitors,
    SetMonitorBrightness,
    SetMonitorContrast,
    SetMonitorVcp,
    SetGpuPower,
    SetStaticColors,
    SetBacklight,
    SetBrightness,
    SetIdleBacklight,
    SetAnimEffect,
    UpdateAnimParams,
    ApplyGpuMode,
    ToggleAutoStart,
    ToggleOfficialHub,
};

struct HwCmd {
    HwCmdKind kind = HwCmdKind::RefreshAll;
    ThermalProfile profile = ThermalProfile::Balanced;
    bool flag = false;
    uint8_t value = 0;
    uint32_t u32_val = 0;
    uint32_t vcp_val = 0;
    int int_a = 0;
    int int_b = 0;
    GpuPowerState gpu_power{};
    BiosPowerLimits bios_power{};
    FourZoneColors colors{};
    RgbEffect effect = RgbEffect::Static;
    GpuMode gpu_mode = GpuMode::Unknown;
    FanCurvePoints curve_points = GetFanCurvePreset(FanCurvePreset::Balanced);
    AutomationConfig auto_cfg{};
    AdaptivePowerConfig adaptive_power{};
    std::wstring text;
};

// Thread-safe snapshot published from HardwareWorker to the UI thread.
struct SharedSnapshot {
    uint64_t static_gen = 0;  // Incremented only when sys_info/caps/disp_info/hub_status/external_monitors change.
    bool bios_ready = false;
    SystemInfo sys_info{};
    OmenCapabilities caps{};
    SystemTelemetry tel{};
    BiosSensors bios_sensors{};
    PowerDiagnostics power_diag{};
    std::vector<uint32_t> fan_rpms;
    DisplayModeInfo disp_info{};
    WinPowerOverlay win_power = WinPowerOverlay::Unknown;
    bool autostart_enabled = false;
    OfficialHubStatus hub_status{};

    bool max_fan_on = false;
    bool manual_fan_active = false;
    uint8_t manual_fan_pct = 50;
    bool fan_curve_active = false;
    bool profile_fan_active = false;
    uint8_t fan_curve_target_pct = 0;
    uint32_t fan_target_rpm = 0;
    bool fan_idle_mode = false;
    int fan_curve_temp_c = 0;
    bool fan_curve_has_cpu = false;
    std::wstring fan_curve_source;
    std::wstring fan_driver_sensor;
    bool clean_creek_running = false;
    int clean_creek_remaining_sec = 0;

    std::vector<ExternalMonitorInfo> external_monitors;
    bool monitors_scanned = false;

    ThermalProfile effective_profile = ThermalProfile::Balanced;
    bool auto_battery_eco_active = false;
    bool auto_game_boost_active = false;
    std::wstring auto_active_game;

    bool gov_active = false;
    uint16_t gov_active_pl1 = 0;
    PowerClipReason gov_clip_reason = PowerClipReason::None;

    GpuPowerState gpu_power{};
    GpuMode current_gpu_mode = GpuMode::Unknown;

    bool nvapi_queried = false;
    bool nvapi_fps_ok = false;
    uint32_t nvapi_max_fps = 0;
    bool nvapi_eco_cap_active = false;
    NvGpuClockInfo nvapi_clocks{};

    FourZoneColors zone_colors{};
    BacklightState backlight{true, 100, 0xE4};
    int last_temp_c = 50;
    size_t hid_dev_count = 0;
    bool has_hid_lamp = false;

    std::wstring status_msg = L"Initializing hardware...";
    double working_set_mb = 0.0;
};

void AssignIfDiff(std::wstring& dst, const std::wstring& src) {
    if (dst != src) dst = src;
}

void CopySnapshot(SharedSnapshot& dst, const SharedSnapshot& src) {
    if (dst.static_gen != src.static_gen) {
        dst.static_gen = src.static_gen;
        dst.sys_info = src.sys_info;
        dst.caps = src.caps;
        dst.disp_info = src.disp_info;
        dst.hub_status = src.hub_status;
        dst.external_monitors = src.external_monitors;
        dst.monitors_scanned = src.monitors_scanned;
    }
    dst.bios_ready = src.bios_ready;
    dst.tel.cpu_usage_pct = src.tel.cpu_usage_pct;
    dst.tel.cpu_temp_c = src.tel.cpu_temp_c;
    dst.tel.ram_used_mb = src.tel.ram_used_mb;
    dst.tel.ram_total_mb = src.tel.ram_total_mb;
    dst.tel.ram_load_pct = src.tel.ram_load_pct;
    dst.tel.on_ac_power = src.tel.on_ac_power;
    dst.tel.battery_pct = src.tel.battery_pct;
    dst.tel.battery_charging = src.tel.battery_charging;
    dst.tel.nv.available = src.tel.nv.available;
    dst.tel.nv.sleeping = src.tel.nv.sleeping;
    AssignIfDiff(dst.tel.nv.name, src.tel.nv.name);
    AssignIfDiff(dst.tel.nv.driver_version, src.tel.nv.driver_version);
    dst.tel.nv.temp_c = src.tel.nv.temp_c;
    dst.tel.nv.gpu_util_pct = src.tel.nv.gpu_util_pct;
    dst.tel.nv.mem_util_pct = src.tel.nv.mem_util_pct;
    dst.tel.nv.power_watts = src.tel.nv.power_watts;
    dst.tel.nv.power_limit_watts = src.tel.nv.power_limit_watts;
    dst.tel.nv.core_clock_mhz = src.tel.nv.core_clock_mhz;
    dst.tel.nv.mem_clock_mhz = src.tel.nv.mem_clock_mhz;
    dst.tel.nv.vram_used_mb = src.tel.nv.vram_used_mb;
    dst.tel.nv.vram_total_mb = src.tel.nv.vram_total_mb;
    dst.bios_sensors = src.bios_sensors;
    dst.power_diag = src.power_diag;
    if (dst.fan_rpms != src.fan_rpms) dst.fan_rpms = src.fan_rpms;
    dst.win_power = src.win_power;
    dst.autostart_enabled = src.autostart_enabled;
    dst.max_fan_on = src.max_fan_on;
    dst.manual_fan_active = src.manual_fan_active;
    dst.manual_fan_pct = src.manual_fan_pct;
    dst.fan_curve_active = src.fan_curve_active;
    dst.profile_fan_active = src.profile_fan_active;
    dst.fan_curve_target_pct = src.fan_curve_target_pct;
    dst.fan_target_rpm = src.fan_target_rpm;
    dst.fan_idle_mode = src.fan_idle_mode;
    dst.fan_curve_temp_c = src.fan_curve_temp_c;
    dst.fan_curve_has_cpu = src.fan_curve_has_cpu;
    AssignIfDiff(dst.fan_curve_source, src.fan_curve_source);
    AssignIfDiff(dst.fan_driver_sensor, src.fan_driver_sensor);
    dst.clean_creek_running = src.clean_creek_running;
    dst.clean_creek_remaining_sec = src.clean_creek_remaining_sec;
    dst.effective_profile = src.effective_profile;
    dst.auto_battery_eco_active = src.auto_battery_eco_active;
    dst.auto_game_boost_active = src.auto_game_boost_active;
    AssignIfDiff(dst.auto_active_game, src.auto_active_game);
    dst.gov_active = src.gov_active;
    dst.gov_active_pl1 = src.gov_active_pl1;
    dst.gov_clip_reason = src.gov_clip_reason;
    dst.gpu_power = src.gpu_power;
    dst.current_gpu_mode = src.current_gpu_mode;
    dst.nvapi_queried = src.nvapi_queried;
    dst.nvapi_fps_ok = src.nvapi_fps_ok;
    dst.nvapi_max_fps = src.nvapi_max_fps;
    dst.nvapi_eco_cap_active = src.nvapi_eco_cap_active;
    dst.nvapi_clocks = src.nvapi_clocks;
    dst.zone_colors = src.zone_colors;
    dst.backlight = src.backlight;
    dst.last_temp_c = src.last_temp_c;
    dst.hid_dev_count = src.hid_dev_count;
    dst.has_hid_lamp = src.has_hid_lamp;
    AssignIfDiff(dst.status_msg, src.status_msg);
    dst.working_set_mb = src.working_set_mb;
}

struct AppState {
    HINSTANCE hinst = nullptr;
    HWND hwnd = nullptr;
    HANDLE instance_mutex = nullptr;
    UINT dpi = 96;
    UINT msg_taskbar_created = 0;
    HICON app_icon = nullptr;
    bool tray_registered = false;
    std::wstring last_tray_tip;
    bool really_quitting = false;
    bool start_in_tray = false;

    // UI-only rendering & interaction state (never touched by worker threads)
    D2dCanvas canvas{};
    int active_page = 0;  // 0=Dashboard, 1=Performance, 2=Lighting, 3=Automation, 4=Device, 5=Displays/MUX, 6=Settings, 7=About
    int perf_subtab = 0;  // 0=Profiles & Fans, 1=Power & CleanCreek
    int disp_subtab = 0;  // 0=GPU MUX, 1=External Monitors
    int selected_mon_idx = 0;
    bool monitors_auto_scanned = false;
    bool nvapi_auto_queried = false;
    int about_ver_clicks = 0;
    int hovered_id = ID_NONE;
    int dragging_slider_id = ID_NONE;
    int dragging_curve_idx = -1;
    UiRect curve_plot_rect{};
    bool tracking_mouse = false;
    bool main_acrylic = false;
    COLORREF custom_colors[16]{};

    // Floating Fn+P OSD state (UI thread only)
    HWND osd_hwnd = nullptr;
    UINT osd_dpi = 96;
    D2dCanvas osd_canvas{};
    bool osd_canvas_ready = false;
    bool osd_acrylic = false;
    bool osd_visible = false;
    bool osd_dirty = false;
    int osd_selected_idx = 1;
    int osd_hovered_id = ID_NONE;
    ULONGLONG osd_deadline_ms = 0;
    ULONGLONG osd_duration_ms = kOsdFirstShowMs;

    // Floating always-on-top click-through Vitals HUD state (UI thread only)
    HWND hud_hwnd = nullptr;
    UINT hud_dpi = 96;
    D2dCanvas hud_canvas{};
    bool hud_canvas_ready = false;
    bool hud_visible = false;
    std::wstring last_hud_key;

    // UI-thread local copy of latest snapshot + user selections
    AppConfig cfg{};
    bool config_loaded = false;
    SharedSnapshot ui{};
    FourZoneColors displayed_colors{};
    RgbAnimConfig anim_cfg{};
    GpuMode selected_gpu_mode = GpuMode::Unknown;
    bool gpu_selection_initialized = false;

    // Worker thread synchronization (locks held only for microseconds during copies)
    std::atomic<bool> stop_workers{false};
    std::atomic<bool> ui_visible{false};
    std::atomic<int> ui_page{0};
    std::atomic<bool> hud_enabled{false};
    std::atomic<bool> snap_dirty{false};

    std::mutex snap_mtx;
    SharedSnapshot shared_snap{};
    FourZoneColors shared_anim_frame{};
    std::wstring gpu_result_msg;
    bool gpu_result_ok = false;

    std::mutex cmd_mtx;
    std::condition_variable cmd_cv;
    std::deque<HwCmd> cmd_queue;

    std::thread hw_thread;
    std::thread ev_thread;
};

std::array<ProfileSlot, 4> GetProfileSlots(const SharedSnapshot& s) {
    bool has_unleashed = (!s.bios_ready || s.caps.design.extreme_mode_supported);
    if (has_unleashed) {
        return {{
            {ThermalProfile::Eco,         L"Eco",         L"Quiet & max battery",    L"Max battery",    palette::kGreen},
            {ThermalProfile::Balanced,    L"Balanced",    L"Adaptive thermal curve", L"Daily adaptive", palette::kCyan},
            {ThermalProfile::Performance, L"Performance", L"High TDP & boost",       L"High boost",     palette::kAmber},
            {ThermalProfile::Unleashed,   L"Unleashed",   L"Max power (BIOS L8)",    L"Unleashed L8",   palette::kAccent},
        }};
    }
    return {{
        {ThermalProfile::Eco,         L"Eco",         L"Quiet & max battery",    L"Max battery",    palette::kGreen},
        {ThermalProfile::Cool,        L"Cool",        L"Lower chassis temps",    L"Cooler deck",    palette::kCyan},
        {ThermalProfile::Balanced,    L"Balanced",    L"Adaptive thermal curve", L"Daily adaptive", 0x60A5FA},
        {ThermalProfile::Performance, L"Performance", L"Max TDP & boost clocks", L"Max boost",      palette::kAccent},
    }};
}

std::wstring FormatFloat1(double v) {
    wchar_t buf[32];
    swprintf_s(buf, L"%.1f", v);
    return buf;
}

std::wstring FormatUptime() {
    ULONGLONG sec = GetTickCount64() / 1000ULL;
    ULONGLONG days = sec / 86400ULL;
    ULONGLONG hrs = (sec % 86400ULL) / 3600ULL;
    ULONGLONG mins = (sec % 3600ULL) / 60ULL;
    std::wstring out;
    if (days > 0) out += std::to_wstring(days) + L"d ";
    out += std::to_wstring(hrs) + L"h " + std::to_wstring(mins) + L"m";
    return out;
}

double ReadWorkingSetMb() {
    PROCESS_MEMORY_COUNTERS_EX2 pmc2{};
    pmc2.cb = sizeof(pmc2);
    if (GetProcessMemoryInfo(GetCurrentProcess(),
                             reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&pmc2),
                             sizeof(pmc2)) &&
        pmc2.PrivateWorkingSetSize > 0) {
        return static_cast<double>(pmc2.PrivateWorkingSetSize) / (1024.0 * 1024.0);
    }
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        return static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
    }
    return 0.0;
}

void RequestRepaint(AppState& st) {
    if (st.hwnd && IsWindowVisible(st.hwnd) && !IsIconic(st.hwnd)) {
        InvalidateRect(st.hwnd, nullptr, FALSE);
    }
}

void PersistConfig(AppState& st) {
    st.cfg.rgb_effect = st.anim_cfg.effect;
    st.cfg.rgb_speed = st.anim_cfg.speed;
    st.cfg.rgb_reverse = st.anim_cfg.reverse;
    st.cfg.zone_colors = st.ui.zone_colors;
    st.cfg.backlight_on = st.ui.backlight.enabled;
    st.cfg.backlight_brightness = st.ui.backlight.brightness;
    SaveAppConfig(st.cfg);
}

void EnqueueCmd(AppState& st, HwCmd cmd, bool coalesce_same_kind = false) {
    {
        std::lock_guard<std::mutex> lk(st.cmd_mtx);
        if (coalesce_same_kind) {
            for (auto& existing : st.cmd_queue) {
                if (existing.kind == cmd.kind) {
                    existing = std::move(cmd);
                    st.cmd_cv.notify_one();
                    return;
                }
            }
        }
        st.cmd_queue.push_back(std::move(cmd));
    }
    st.cmd_cv.notify_one();
}

void SetUiStatusLocal(AppState& st, const std::wstring& msg) {
    st.ui.status_msg = msg;
    st.ui.working_set_mb = ReadWorkingSetMb();
    RequestRepaint(st);
}

void UpdateTrayTooltip(AppState& st) {
    if (!st.tray_registered || !st.hwnd) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = st.hwnd;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_TIP;

    std::wstring tip = L"BadOmen";
    if (st.ui.tel.nv.available && st.ui.tel.nv.temp_c > 0) {
        tip += L" \u2022 GPU " + std::to_wstring(st.ui.tel.nv.temp_c) + L"\u00B0C";
    } else if (st.ui.bios_sensors.ir_temp_c > 0) {
        tip += L" \u2022 IR " + std::to_wstring(st.ui.bios_sensors.ir_temp_c) + L"\u00B0C";
    }
    if (st.anim_cfg.effect != RgbEffect::Static) {
        tip += L" \u2022 " + std::wstring(RgbEffectName(st.anim_cfg.effect));
    } else {
        tip += L" \u2022 " + std::wstring(ThermalProfileName(st.cfg.thermal_profile));
    }

    if (tip == st.last_tray_tip) return;
    st.last_tray_tip = tip;
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void RegisterTrayIcon(AppState& st) {
    if (!st.hwnd) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = st.hwnd;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_TRAYICON;
    nid.hIcon = st.app_icon ? st.app_icon : LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(nid.szTip, L"BadOmen \u2022 Background Service");
    if (Shell_NotifyIconW(NIM_ADD, &nid)) {
        st.tray_registered = true;
        st.last_tray_tip.clear();
        UpdateTrayTooltip(st);
    }
}

void UnregisterTrayIcon(AppState& st) {
    if (!st.tray_registered || !st.hwnd) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = st.hwnd;
    nid.uID = kTrayIconId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    st.tray_registered = false;
    st.last_tray_tip.clear();
}

void HideToTray(AppState& st) {
    if (!st.tray_registered) RegisterTrayIcon(st);
    st.ui_visible.store(false, std::memory_order_relaxed);
    ShowWindow(st.hwnd, SW_HIDE);
    st.canvas.DiscardTarget();
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
}

void SyncSnapshotToUi(AppState& st);

void ShowFromTray(AppState& st) {
    st.ui_visible.store(true, std::memory_order_relaxed);
    if (st.snap_dirty.exchange(false, std::memory_order_acq_rel)) {
        SyncSnapshotToUi(st);
    }
    if (IsIconic(st.hwnd)) ShowWindow(st.hwnd, SW_RESTORE);
    else ShowWindow(st.hwnd, SW_SHOW);

    HWND fg = GetForegroundWindow();
    if (fg && fg != st.hwnd) {
        DWORD fg_tid = GetWindowThreadProcessId(fg, nullptr);
        DWORD cur_tid = GetCurrentThreadId();
        if (fg_tid != cur_tid) {
            AttachThreadInput(fg_tid, cur_tid, TRUE);
            BringWindowToTop(st.hwnd);
            SetForegroundWindow(st.hwnd);
            AttachThreadInput(fg_tid, cur_tid, FALSE);
        } else {
            BringWindowToTop(st.hwnd);
            SetForegroundWindow(st.hwnd);
        }
    } else {
        BringWindowToTop(st.hwnd);
        SetForegroundWindow(st.hwnd);
    }
    RequestRepaint(st);
}

void CloseOsd(AppState& st);
void HideHud(AppState& st);
void UpdateVitalsHud(AppState& st);

void StopWorkers(AppState& st) {
    st.stop_workers.store(true, std::memory_order_release);
    st.cmd_cv.notify_all();
    if (st.hw_thread.joinable()) st.hw_thread.join();
    if (st.ev_thread.joinable()) st.ev_thread.join();
}

void QuitApp(AppState& st) {
    st.really_quitting = true;
    CloseOsd(st);
    HideHud(st);
    if (st.osd_hwnd) {
        DestroyWindow(st.osd_hwnd);
        st.osd_hwnd = nullptr;
    }
    if (st.hud_hwnd) {
        DestroyWindow(st.hud_hwnd);
        st.hud_hwnd = nullptr;
    }
    PersistConfig(st);
    UnregisterTrayIcon(st);
    if (st.hwnd) {
        KillTimer(st.hwnd, kTimerOsdTick);
        DestroyWindow(st.hwnd);
    }
}

// ============================================================================
// Background Worker #1: Hardware I/O, Telemetry, Animations & Fan Keepalive
// ============================================================================

void HardwareWorkerMain(AppState* st) {
    ComScope com(COINIT_MULTITHREADED);

    HpWmiBios bios;
    CpuUsageSampler cpu_sampler;
    AcpiThermalMonitor acpi_thermal;
    NvmlMonitor nvml;
    std::vector<HidLightingDevice> hid_devs;
    int hid_lamp_idx = -1;

    SharedSnapshot local{};
    local.static_gen = 1;
    local.zone_colors = st->cfg.zone_colors;
    local.backlight.enabled = st->cfg.backlight_on;
    local.backlight.brightness = st->cfg.backlight_brightness;

    RgbAnimConfig anim_cfg{};
    anim_cfg.effect = RgbEffect::Static;
    anim_cfg.speed = st->cfg.rgb_speed;
    anim_cfg.reverse = st->cfg.rgb_reverse;
    anim_cfg.base_colors = local.zone_colors;

    std::vector<uint8_t> cached_rgb_buf;
    FourZoneColors last_hw_frame{};
    bool has_last_hw_frame = false;
    std::vector<uint8_t> manual_fan_levels;
    ThermalProfile current_profile = st->cfg.thermal_profile;
    bool sync_win_power = st->cfg.sync_win_power;
    local.effective_profile = current_profile;

    // Custom fan curve & HP-style 3-sensor Profile Auto fan state
    FanCurvePoints curve_points = st->cfg.fan_curve_points;
    SanitizeFanCurve(curve_points);
    FanCurveController curve_ctrl;
    SwFanController sw_fan_ctrl;
    std::vector<uint8_t> curve_last_lvls;

    // Battery / AC & Game Auto-Boost state
    AutomationConfig auto_cfg = st->cfg.automation;
    std::vector<std::wstring> auto_exe_list = ParseExeWatchList(auto_cfg.game_boost_exes);
    AutomationEngine auto_engine;
    std::wstring cached_running_game;

    // Closed-loop AC Adaptive Power Governor state
    AdaptivePowerConfig adaptive_cfg = st->cfg.adaptive_power;
    AdaptivePowerGovernor power_gov;
    bool manual_pl_override = false;
    uint16_t manual_pl1_watts = st->cfg.bios_power.pl1_watts;

    // Lazy dynamic NVAPI controller (Eco 60 FPS cap + opt-in P0 GPU clock offsets)
    NvApiController nvapi;
    GpuTuningConfig gpu_tuning = st->cfg.gpu_tuning;
    bool pending_eco_fps_sync = false;
    local.nvapi_eco_cap_active = gpu_tuning.eco_fps_cap_active;

    auto persist_eco_fps_state = [&]() {
        std::wstring p = GetConfigFilePath();
        WritePrivateProfileStringW(L"GpuTuning", L"EcoFpsCapActive",
                                   gpu_tuning.eco_fps_cap_active ? L"1" : L"0", p.c_str());
        std::wstring fps_s = std::to_wstring(gpu_tuning.saved_pre_eco_fps);
        WritePrivateProfileStringW(L"GpuTuning", L"SavedPreEcoFps", fps_s.c_str(), p.c_str());
    };

    auto sync_eco_fps_cap = [&](ThermalProfile prof) {
        if (!gpu_tuning.eco_fps_cap_enabled && !gpu_tuning.eco_fps_cap_active) {
            pending_eco_fps_sync = false;
            return;
        }
        // Never wake a Hybrid/Optimus dGPU sleeping in Runtime D3cold via NvAPI_Initialize/DRS.
        if (local.tel.nv.sleeping && !local.tel.nv.available) {
            pending_eco_fps_sync = true;
            return;
        }
        pending_eco_fps_sync = false;
        std::wstring nerr;
        if (gpu_tuning.eco_fps_cap_enabled && prof == ThermalProfile::Eco) {
            if (!gpu_tuning.eco_fps_cap_active) {
                uint32_t prior = 0;
                if (nvapi.GetMaxFrameRate(prior, nerr)) {
                    gpu_tuning.saved_pre_eco_fps = IsValidMaxFrameRate(prior) ? prior : 0u;
                    uint32_t target = ComputeEcoTargetFps(gpu_tuning.saved_pre_eco_fps);
                    if (nvapi.SetMaxFrameRate(target, nerr)) {
                        gpu_tuning.eco_fps_cap_active = true;
                        local.nvapi_fps_ok = true;
                        local.nvapi_max_fps = target;
                        local.nvapi_eco_cap_active = true;
                        persist_eco_fps_state();
                    }
                }
            }
        } else if (gpu_tuning.eco_fps_cap_active) {
            uint32_t restore = IsValidMaxFrameRate(gpu_tuning.saved_pre_eco_fps)
                                   ? gpu_tuning.saved_pre_eco_fps : 0u;
            if (nvapi.SetMaxFrameRate(restore, nerr)) {
                gpu_tuning.eco_fps_cap_active = false;
                local.nvapi_fps_ok = true;
                local.nvapi_max_fps = restore;
                local.nvapi_eco_cap_active = false;
                persist_eco_fps_state();
            }
        }
    };

    LARGE_INTEGER anim_freq{};
    LARGE_INTEGER anim_start{};
    QueryPerformanceFrequency(&anim_freq);
    QueryPerformanceCounter(&anim_start);

    using clock = std::chrono::steady_clock;
    auto next_telemetry = clock::now() + std::chrono::milliseconds(2000);
    auto next_fan_keepalive = clock::now() + std::chrono::seconds(25);
    auto next_heartbeat = clock::now() + std::chrono::seconds(30);
    auto next_bg_bios_sensors = clock::now();
    auto next_game_scan = clock::now() + std::chrono::milliseconds(1500);
    auto next_anim = clock::now();
    clock::time_point clean_creek_end{};
    clock::time_point next_cc_tick{};

    int last_pub_tip_temp = -999;
    bool last_pub_tip_gpu = false;
    RgbEffect last_pub_tip_eff = RgbEffect::Static;
    ThermalProfile last_pub_tip_prof = ThermalProfile::Unknown;
    bool has_pub_tip = false;

    auto publish = [&](bool post_msg = true) {
        local.effective_profile = current_profile;
        local.auto_battery_eco_active = auto_engine.IsBatteryEcoActive();
        local.auto_game_boost_active = auto_engine.IsGameBoostActive();
        local.auto_active_game = auto_engine.ActiveGameExe();
        local.working_set_mb = ReadWorkingSetMb();
        {
            std::lock_guard<std::mutex> lk(st->snap_mtx);
            CopySnapshot(st->shared_snap, local);
        }
        bool tip_gpu = (local.tel.nv.available && local.tel.nv.temp_c > 0);
        int tip_temp = tip_gpu ? local.tel.nv.temp_c : local.bios_sensors.ir_temp_c;
        bool tip_changed = !has_pub_tip || tip_gpu != last_pub_tip_gpu ||
                           tip_temp != last_pub_tip_temp ||
                           anim_cfg.effect != last_pub_tip_eff ||
                           current_profile != last_pub_tip_prof;
        last_pub_tip_gpu = tip_gpu;
        last_pub_tip_temp = tip_temp;
        last_pub_tip_eff = anim_cfg.effect;
        last_pub_tip_prof = current_profile;
        has_pub_tip = true;

        if (post_msg && st->hwnd && !st->stop_workers.load(std::memory_order_relaxed)) {
            bool need_ui_wake = st->ui_visible.load(std::memory_order_relaxed) ||
                                st->hud_enabled.load(std::memory_order_relaxed) ||
                                tip_changed;
            if (need_ui_wake) {
                st->snap_dirty.store(false, std::memory_order_relaxed);
                PostMessageW(st->hwnd, WM_APP_HW_UPDATE, 0, 0);
            } else {
                st->snap_dirty.store(true, std::memory_order_release);
            }
        }
    };

    auto should_run_profile_auto_fans = [&](ThermalProfile prof) -> bool {
        return local.bios_ready &&
               local.caps.sw_fan_control_supported &&
               local.caps.fan_table.valid() &&
               local.tel.on_ac_power &&
               !local.max_fan_on &&
               !local.manual_fan_active &&
               !local.fan_curve_active &&
               !local.clean_creek_running &&
               (prof == ThermalProfile::Balanced ||
                prof == ThermalProfile::Performance ||
                prof == ThermalProfile::Unleashed);
    };

    auto step_fan_curve = [&](bool force_write) {
        int active_ir = local.caps.design.use_board_sensor_as_ir
                            ? local.bios_sensors.ambient_temp_c
                            : local.bios_sensors.ir_temp_c;
        auto sr = ResolveFanCurveSensor(
            local.tel.cpu_temp_c,
            local.tel.nv.available ? local.tel.nv.temp_c : -1,
            active_ir,
            local.bios_sensors.pch_temp_c,
            local.bios_sensors.vrm_temp_c);
        local.fan_curve_has_cpu = sr.has_cpu_temp;
        local.fan_curve_source = sr.source_label;

        const bool use_custom = local.bios_ready && local.fan_curve_active && local.caps.fan_table.valid();
        const bool use_profile = !use_custom && should_run_profile_auto_fans(current_profile);
        const bool was_profile = local.profile_fan_active;
        local.profile_fan_active = use_profile;

        if (!use_custom && !use_profile) {
            if (was_profile && local.bios_ready && !local.max_fan_on &&
                !local.manual_fan_active && !local.clean_creek_running) {
                OmenHardware hw(bios);
                std::wstring err;
                hw.SetFanAuto(current_profile, local.caps.design.thermal_policy_version, err);
                curve_ctrl.Reset();
                sw_fan_ctrl.Reset();
                curve_last_lvls.clear();
                local.fan_idle_mode = false;
                local.fan_target_rpm = 0;
            }
            return;
        }

        std::vector<uint8_t> lvls;
        if (use_custom) {
            uint8_t target_pct = curve_ctrl.UpdateSensors(
                curve_points,
                local.tel.cpu_temp_c,
                local.tel.nv.available ? local.tel.nv.temp_c : -1,
                active_ir);
            local.fan_curve_temp_c = curve_ctrl.SmoothedTempC();
            local.fan_curve_target_pct = target_pct;
            local.fan_idle_mode = (target_pct == 0);
            local.fan_driver_sensor = L"Custom";
            lvls = (target_pct == 0) ? FanLevelsForCpuRpm(local.caps.fan_table, 0)
                                     : FanLevelsForPercent(local.caps.fan_table, target_pct);
            local.fan_target_rpm = lvls.empty() ? 0u : static_cast<uint32_t>(lvls[0]) * 100u;
        } else {
            SwFanDecision dec = sw_fan_ctrl.Update(
                current_profile,
                local.caps.fan_table,
                local.tel.cpu_temp_c,
                local.tel.nv.available ? local.tel.nv.temp_c : -1,
                active_ir,
                force_write);
            local.fan_curve_temp_c = dec.ewma_cpu_c;
            local.fan_curve_target_pct = dec.target_pct;
            local.fan_target_rpm = static_cast<uint32_t>(dec.target_cpu_level) * 100u;
            local.fan_idle_mode = dec.idle_mode;
            local.fan_driver_sensor = dec.driver_sensor ? dec.driver_sensor : L"CPU";
            lvls = FanLevelsForCpuRpm(local.caps.fan_table, dec.target_cpu_level);
        }

        if (!lvls.empty() && (force_write || lvls != curve_last_lvls || clock::now() >= next_fan_keepalive)) {
            OmenHardware hw(bios);
            std::wstring err;
            bool ok = false;
            if (local.caps.desktop_sw_fan_supported) {
                std::vector<uint8_t> dt_lvls(7, 0xFFu);
                uint8_t pct = local.fan_curve_target_pct;
                for (size_t i = 0; i < local.caps.fan_roles.size() && i < 7; ++i) {
                    if (local.caps.fan_roles[i] != FanRole::Unsupported &&
                        local.caps.fan_roles[i] != FanRole::Pump) {
                        dt_lvls[i] = pct;
                    }
                }
                ok = hw.SetDesktopFanLevels(dt_lvls, err);
            } else {
                ok = hw.SetFanLevels(lvls, err);
            }
            if (ok) {
                curve_last_lvls = lvls;
                next_fan_keepalive = clock::now() + std::chrono::seconds(25);
            }
        }
    };

    auto step_power_governor = [&](bool force_ir) {
        if (!local.bios_ready) {
            local.gov_active = false;
            return;
        }
        int active_ir = local.caps.design.use_board_sensor_as_ir
                            ? local.bios_sensors.ambient_temp_c
                            : local.bios_sensors.ir_temp_c;
        AdaptivePowerInputs in{};
        in.profile = current_profile;
        in.on_ac_power = local.tel.on_ac_power;
        in.low_wattage_adapter = local.power_diag.low_wattage_adapter;
        in.max_fan_on = local.max_fan_on;
        in.manual_pl_override = manual_pl_override;
        in.manual_pl1_watts = manual_pl1_watts;
        in.shipping_adapter_watts = local.caps.design.shipping_adapter_watts;
        in.live_adapter_watts = local.power_diag.has_adapter ? local.power_diag.adapter_watts : 0;
        in.two_byte_pl_supported = local.caps.design.two_byte_power_limit_supported;
        in.default_concurrent_tdp = local.caps.design.default_concurrent_tdp;
        in.is_intel = IsIntelCpuName(local.sys_info.cpu_name);
        in.default_pl4_watts = local.caps.design.default_pl4_watts;
        in.cpu_temp_c = local.tel.cpu_temp_c;
        in.gpu_temp_c = local.tel.nv.available ? local.tel.nv.temp_c : -1;
        in.gpu_util_pct = local.tel.nv.available ? local.tel.nv.gpu_util_pct : -1;
        in.gpu_power_watts = local.tel.nv.available ? local.tel.nv.power_watts : -1.0;
        in.ir_temp_c = active_ir;
        in.pch_temp_c = local.bios_sensors.pch_temp_c;
        in.vrm_temp_c = local.bios_sensors.vrm_temp_c;
        in.battery_pct = local.tel.battery_pct;
        in.bios_throttling = local.power_diag.has_throttling && local.power_diag.thermal_throttling;

        AdaptivePowerActions act = power_gov.Step(adaptive_cfg, in, force_ir);
        local.gov_active = adaptive_cfg.enabled && local.tel.on_ac_power &&
                           (current_profile == ThermalProfile::Balanced ||
                            current_profile == ThermalProfile::Performance ||
                            current_profile == ThermalProfile::Unleashed);
        local.gov_active_pl1 = act.active_pl1_watts;
        local.gov_clip_reason = act.clip_reason;

        OmenHardware hw(bios);
        std::wstring perr;
        if (act.write_pl1) {
            hw.SetCpuPowerLimits(act.pl1_watts, act.pl2_watts,
                                 local.caps.design.two_byte_power_limit_supported, perr,
                                 in.is_intel);
        }
        if (act.write_gpu_power && local.caps.gpu_power_supported) {
            if (hw.SetGpuPower(act.gpu_power, perr)) {
                local.gpu_power = act.gpu_power;
                if (act.reassert_tpp_watts > 0) {
                    hw.SetConcurrentTdp(act.reassert_tpp_watts, perr);
                }
            }
        }
        if (act.write_pl4) {
            hw.SetCpuPl4(act.pl4_watts, local.caps.design.two_byte_power_limit_supported, perr);
        }
    };

    auto apply_profile = [&](ThermalProfile prof, bool do_win_sync) {
        if (!local.bios_ready) {
            local.status_msg = L"Run as Administrator to change BIOS thermal profile.";
            return;
        }
        OmenHardware hw(bios);
        std::wstring err;
        ThermalPolicyVersion ver = local.caps.design.thermal_policy_version;
        const bool sw_fan_mode = local.manual_fan_active || local.fan_curve_active ||
                                 should_run_profile_auto_fans(prof);
        if (sw_fan_mode && local.max_fan_on) {
            std::wstring merr;
            hw.SetMaxFan(false, merr);
            local.max_fan_on = false;
        }
        if (!hw.SetThermalProfile(prof, ver, !sw_fan_mode, err)) {
            local.status_msg = L"Thermal mode failed: " + err;
            return;
        }
        current_profile = prof;
        manual_pl_override = false;

        // 1. Update GPU cTGP / Dynamic Boost (PPAB) / GPS=87 on every profile switch
        //    (matches HP AdaptivePowerControlV1.UpdateTgpPpab).
        if (local.caps.gpu_power_supported) {
            GpuPowerState gp = GpuPowerForProfile(prof);
            std::wstring gerr;
            if (hw.SetGpuPower(gp, gerr)) local.gpu_power = gp;
        }

        // 2. Apply per-profile CPU PL1/PL2 & Concurrent TDP (TPP) via BIOS WMI
        //    (matches HP AdaptivePowerControlV1.ProcessModeChange + SetConcurrentTdp).
        {
            ProfilePowerTarget pt = ProfilePowerDefaults(
                prof, local.caps.design.shipping_adapter_watts,
                local.caps.design.two_byte_power_limit_supported,
                local.caps.design.default_concurrent_tdp);
            std::wstring perr;
            hw.SetCpuPowerLimits(pt.pl1_watts, pt.pl2_watts,
                                 local.caps.design.two_byte_power_limit_supported, perr,
                                 IsIntelCpuName(local.sys_info.cpu_name));
            if (pt.concurrent_tdp > 0) {
                hw.SetConcurrentTdp(pt.concurrent_tdp, perr);
            }
            power_gov.Reset(prof, pt.pl1_watts, pt.pl2_watts, local.gpu_power);
            local.gov_active = adaptive_cfg.enabled && local.tel.on_ac_power &&
                               (prof == ThermalProfile::Balanced ||
                                prof == ThermalProfile::Performance ||
                                prof == ThermalProfile::Unleashed);
            local.gov_active_pl1 = pt.pl1_watts;
            local.gov_clip_reason = PowerClipReason::None;
        }

        // 3. Immediately update fan speeds for the new profile so Unleashed/Balanced react right away.
        curve_ctrl.Reset();
        sw_fan_ctrl.Reset();
        curve_last_lvls.clear();
        if (local.manual_fan_active && !manual_fan_levels.empty()) {
            std::wstring ferr;
            hw.SetFanLevels(manual_fan_levels, ferr);
            next_fan_keepalive = clock::now() + std::chrono::seconds(25);
        } else if (local.fan_curve_active || should_run_profile_auto_fans(prof)) {
            step_fan_curve(true);
        } else if (!local.max_fan_on && !local.clean_creek_running) {
            local.profile_fan_active = false;
            std::wstring ferr;
            hw.SetFanLevels({0, 0}, ferr);
        }

        // 4. Optional NVIDIA Eco 60 FPS Cap (matches HP Entry.SetNvidiaMaxFrameRate).
        sync_eco_fps_cap(prof);

        std::wstring msg = L"Performance profile: " + std::wstring(ThermalProfileName(prof));
        if (do_win_sync) {
            WinPowerOverlay ov = WinPowerOverlay::Balanced;
            if (prof == ThermalProfile::Eco || prof == ThermalProfile::Cool || prof == ThermalProfile::Quiet) {
                ov = WinPowerOverlay::BestEfficiency;
            } else if (prof == ThermalProfile::Performance || prof == ThermalProfile::Unleashed) {
                ov = WinPowerOverlay::BestPerformance;
            }
            std::wstring perr;
            if (SetWinPowerOverlay(ov, perr)) {
                local.win_power = ov;
                msg += L" + Windows " + std::wstring(WinPowerOverlayName(ov));
            }
        }
        local.status_msg = msg;
    };

    auto start_anim = [&](RgbEffect eff) {
        if (eff == RgbEffect::Static) {
            anim_cfg.effect = RgbEffect::Static;
            has_last_hw_frame = false;
            if (local.bios_ready && local.caps.wmi_rgb_zone_count > 0) {
                OmenHardware hw(bios);
                std::wstring err;
                hw.WriteFourZoneColorsCached(cached_rgb_buf, local.zone_colors, err);
            }
            {
                std::lock_guard<std::mutex> lk(st->snap_mtx);
                st->shared_anim_frame = local.zone_colors;
            }
            local.status_msg = L"Lighting set to Static mode.";
            return;
        }

        anim_cfg.effect = eff;
        anim_cfg.base_colors = local.zone_colors;
        anim_cfg.thermal_temp_c = local.last_temp_c;
        has_last_hw_frame = false;
        QueryPerformanceCounter(&anim_start);

        if (local.bios_ready && local.caps.wmi_rgb_zone_count > 0) {
            OmenHardware hw(bios);
            std::wstring err;
            if (cached_rgb_buf.size() < wmi_cmd::kFourZoneBufferSize) {
                hw.ReadRawFourZoneBuffer(cached_rgb_buf, err);
            }
            if (local.caps.wmi_backlight_supported && !local.backlight.enabled) {
                uint8_t lvl = local.backlight.brightness == 0 ? 100 : local.backlight.brightness;
                if (hw.SetBacklight(true, lvl, err)) {
                    local.backlight.enabled = true;
                    local.backlight.brightness = lvl;
                }
            }
        }
        std::wstring msg = L"Animation active: " + std::wstring(RgbEffectName(eff));
        if (!local.bios_ready && hid_lamp_idx < 0) {
            msg += L" (preview only; elevate for BIOS hardware control)";
        }
        local.status_msg = msg;
    };

    auto do_full_refresh = [&](bool is_initial) {
        std::wstring err;
        QuerySystemInfo(local.sys_info, err);
        QueryPrimaryDisplayMode(local.disp_info);
        GetWinPowerOverlay(local.win_power);

        hid_devs = EnumerateHidLightingDevices();
        local.hid_dev_count = hid_devs.size();
        hid_lamp_idx = -1;
        for (size_t i = 0; i < hid_devs.size(); ++i) {
            if (hid_devs[i].is_lamp_array && !hid_devs[i].is_virtual_vhf && hid_devs[i].lamp_count > 0) {
                hid_lamp_idx = static_cast<int>(i);
                break;
            }
        }
        local.has_hid_lamp = (hid_lamp_idx >= 0);

        if (!bios.IsConnected()) {
            HRESULT hr = bios.Connect(err);
            local.bios_ready = SUCCEEDED(hr);
        }

        if (local.bios_ready) {
            OmenHardware hw(bios);
            hw.ProbeCapabilities(local.caps, local.sys_info.baseboard_product, local.sys_info.is_desktop);

            // Crash recovery: if a prior CleanCreek reverse-fan cycle was interrupted, clear it immediately.
            if (is_initial && GetCleanCreekDirtyFlag()) {
                if (local.caps.clean_creek_supported) {
                    hw.StopModernCleanCreek(local.caps.fan_count, local.caps.clean_creek_fan_mask,
                                            current_profile, local.caps.design.thermal_policy_version, err);
                }
                SetCleanCreekDirtyFlag(false);
            }

            bool no_reboot = false;
            hw.GetGpuMode(local.current_gpu_mode, no_reboot, err);
            hw.GetMaxFan(local.max_fan_on, err);
            hw.GetGpuPower(local.gpu_power, err);
            hw.GetBacklight(local.backlight, err);
            if (anim_cfg.effect == RgbEffect::Static && (!is_initial || !st->config_loaded)) {
                hw.GetFourZoneColors(local.zone_colors, err);
            }
            hw.GetFanSpeeds(local.fan_rpms, err, local.caps.fan_count);
            local.bios_sensors = hw.GetBiosSensors();
            local.power_diag = hw.GetPowerDiagnostics();
        }

        local.tel = PollSystemTelemetry(cpu_sampler, nvml, &acpi_thermal);
        {
            auto sr = ResolveFanCurveSensor(
                local.tel.cpu_temp_c,
                local.tel.nv.available ? local.tel.nv.temp_c : -1,
                local.bios_sensors.ir_temp_c,
                local.bios_sensors.pch_temp_c,
                local.bios_sensors.vrm_temp_c);
            local.fan_curve_has_cpu = sr.has_cpu_temp;
            local.fan_curve_source = sr.source_label;
            if (sr.temp_c > 0) local.last_temp_c = sr.temp_c;
        }

        if (is_initial && st->config_loaded) {
            if (st->cfg.fan_curve_enabled && local.bios_ready && local.caps.fan_table.valid()) {
                local.fan_curve_active = true;
                local.max_fan_on = false;
                local.manual_fan_active = false;
                curve_ctrl.Reset();
                curve_last_lvls.clear();
            }
            if (local.bios_ready && (st->start_in_tray || local.fan_curve_active || should_run_profile_auto_fans(current_profile))) {
                apply_profile(st->cfg.thermal_profile, st->start_in_tray ? st->cfg.sync_win_power : false);
            }
            if (st->cfg.rgb_effect != RgbEffect::Static) {
                start_anim(st->cfg.rgb_effect);
            }
            // Crash recovery: restore prior NVIDIA Max Frame Rate if app exited unexpectedly in Eco cap mode.
            if (gpu_tuning.eco_fps_cap_active &&
                (!gpu_tuning.eco_fps_cap_enabled || current_profile != ThermalProfile::Eco)) {
                sync_eco_fps_cap(current_profile);
            }
        }

        if (local.bios_ready) {
            local.status_msg = L"Connected to HP BIOS WMI (" +
                               std::wstring(ThermalPolicyVersionName(local.caps.design.thermal_policy_version)) + L").";
        } else {
            local.status_msg = L"Limited mode (click Elevate for BIOS fans, MUX & WMI RGB).";
        }
        {
            std::lock_guard<std::mutex> lk(st->snap_mtx);
            st->shared_anim_frame = local.zone_colors;
        }
        SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
        ++local.static_gen;
        publish(true);

        // Defer slower schtasks.exe subprocess queries until after initial UI telemetry is live.
        local.autostart_enabled = IsAutoStartTaskInstalled();
        local.hub_status = QueryOfficialHubStatus();
        ++local.static_gen;
        SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
        publish(true);
    };

    // Initial asynchronous discovery (never stalls window creation!)
    do_full_refresh(true);

    auto stop_clean_creek = [&](const std::wstring& msg) {
        if (!local.clean_creek_running) return;
        local.clean_creek_running = false;
        local.clean_creek_remaining_sec = 0;
        if (local.bios_ready) {
            OmenHardware hw(bios);
            std::wstring err;
            hw.StopModernCleanCreek(local.caps.fan_count, local.caps.clean_creek_fan_mask,
                                    current_profile, local.caps.design.thermal_policy_version, err);
        }
        SetCleanCreekDirtyFlag(false);
        local.status_msg = msg;
    };

    auto run_automation = [&](bool force_game_scan) {
        auto now_t = clock::now();
        if (auto_cfg.game_boost_enabled && local.tel.on_ac_power) {
            if (force_game_scan || now_t >= next_game_scan) {
                cached_running_game = FindRunningWatchedGame(auto_exe_list);
                next_game_scan = now_t + std::chrono::seconds(4);
            }
        } else {
            cached_running_game.clear();
        }

        AutomationInputs in{};
        in.on_ac_power = local.tel.on_ac_power;
        in.current_hz = local.disp_info.current_hz;
        in.supported_hz = local.disp_info.supported_hz;
        in.current_profile = current_profile;
        in.bios_ready = local.bios_ready;
        in.running_game_exe = cached_running_game;

        AutomationActions act = auto_engine.Evaluate(auto_cfg, in);
        bool acted = false;
        if (act.change_hz && act.target_hz > 0) {
            std::wstring err;
            if (SetPrimaryDisplayRefreshRate(act.target_hz, err)) {
                QueryPrimaryDisplayMode(local.disp_info);
                ++local.static_gen;
                acted = true;
            }
        }
        if (act.change_profile && local.bios_ready) {
            apply_profile(act.target_profile, sync_win_power);
            acted = true;
        }
        if (!act.reason.empty()) {
            local.status_msg = act.reason;
            acted = true;
        }
        return acted;
    };

    if (local.fan_curve_active || should_run_profile_auto_fans(current_profile)) {
        step_fan_curve(true);
        publish(true);
    }

    while (!st->stop_workers.load(std::memory_order_acquire)) {
        // 1. Drain any pending UI commands immediately
        std::deque<HwCmd> batch;
        {
            std::unique_lock<std::mutex> lk(st->cmd_mtx);
            if (st->cmd_queue.empty()) {
                auto wake_at = next_telemetry;
                if (anim_cfg.effect != RgbEffect::Static && local.backlight.enabled && next_anim < wake_at) {
                    wake_at = next_anim;
                }
                if ((local.manual_fan_active || local.fan_curve_active || local.profile_fan_active) &&
                    next_fan_keepalive < wake_at) {
                    wake_at = next_fan_keepalive;
                }
                if (local.bios_ready && next_heartbeat < wake_at) {
                    wake_at = next_heartbeat;
                }
                if (local.clean_creek_running && next_cc_tick < wake_at) {
                    wake_at = next_cc_tick;
                }
                st->cmd_cv.wait_until(lk, wake_at, [&] {
                    return st->stop_workers.load(std::memory_order_relaxed) || !st->cmd_queue.empty();
                });
            }
            if (st->stop_workers.load(std::memory_order_acquire)) break;
            batch.swap(st->cmd_queue);
        }

        bool dirty_snap = false;
        for (const auto& cmd : batch) {
            std::wstring err;
            switch (cmd.kind) {
                case HwCmdKind::RefreshAll:
                    do_full_refresh(false);
                    break;

                case HwCmdKind::RefreshHubStatus:
                    local.hub_status = QueryOfficialHubStatus();
                    local.autostart_enabled = IsAutoStartTaskInstalled();
                    ++local.static_gen;
                    dirty_snap = true;
                    break;

                case HwCmdKind::RefreshBacklight:
                    if (local.bios_ready) {
                        bool was_on = local.backlight.enabled;
                        OmenHardware hw(bios);
                        hw.GetBacklight(local.backlight, err);
                        if (!was_on && local.backlight.enabled) {
                            has_last_hw_frame = false;
                            next_anim = clock::now();
                        }
                        dirty_snap = true;
                    }
                    break;

                case HwCmdKind::ApplyProfile:
                    sync_win_power = cmd.flag;
                    auto_engine.NotifyUserProfile(cmd.profile, local.tel.on_ac_power);
                    apply_profile(cmd.profile, cmd.flag);
                    dirty_snap = true;
                    break;

                case HwCmdKind::SetFanAuto:
                    if (local.bios_ready) {
                        OmenHardware hw(bios);
                        local.fan_curve_active = false;
                        local.max_fan_on = false;
                        local.manual_fan_active = false;
                        curve_ctrl.Reset();
                        sw_fan_ctrl.Reset();
                        curve_last_lvls.clear();
                        if (should_run_profile_auto_fans(current_profile)) {
                            hw.EnterSoftwareFanControl(current_profile, local.caps.design.thermal_policy_version, err);
                            step_fan_curve(true);
                            local.status_msg = L"Fans set to Profile Auto (" +
                                               std::wstring(ThermalProfileName(current_profile)) + L" curve).";
                        } else if (hw.SetFanAuto(current_profile, local.caps.design.thermal_policy_version, err)) {
                            local.profile_fan_active = false;
                            local.status_msg = L"Fans restored to BIOS Auto curve.";
                        } else {
                            local.status_msg = L"Fan Auto failed: " + err;
                        }
                        dirty_snap = true;
                    }
                    break;

                case HwCmdKind::ToggleMaxFan:
                    if (local.bios_ready && local.caps.max_fan_supported) {
                        OmenHardware hw(bios);
                        bool target = !local.max_fan_on;
                        if (target) {
                            local.fan_curve_active = false;
                            local.profile_fan_active = false;
                            curve_ctrl.Reset();
                            sw_fan_ctrl.Reset();
                            curve_last_lvls.clear();
                        }
                        if (hw.SetMaxFan(target, err)) {
                            local.max_fan_on = target;
                            if (target) {
                                local.manual_fan_active = false;
                            } else if (should_run_profile_auto_fans(current_profile)) {
                                hw.EnterSoftwareFanControl(current_profile, local.caps.design.thermal_policy_version, err);
                                sw_fan_ctrl.Reset();
                                step_fan_curve(true);
                            }
                            local.status_msg = target ? L"Max Fan mode enabled." : L"Max Fan mode disabled.";
                        } else {
                            local.status_msg = L"Max Fan failed: " + err;
                        }
                        dirty_snap = true;
                    }
                    break;

                case HwCmdKind::SetManualFan:
                    if (local.bios_ready && (local.caps.fan_table.valid() || local.caps.desktop_sw_fan_supported)) {
                        local.fan_curve_active = false;
                        local.profile_fan_active = false;
                        curve_ctrl.Reset();
                        sw_fan_ctrl.Reset();
                        curve_last_lvls.clear();
                        local.manual_fan_pct = std::clamp<uint8_t>(cmd.value, 0, 100);
                        OmenHardware hw(bios);
                        if (local.caps.desktop_sw_fan_supported) {
                            std::vector<uint8_t> dt_lvls(7, 0xFFu);
                            for (size_t i = 0; i < local.caps.fan_roles.size() && i < 7; ++i) {
                                if (local.caps.fan_roles[i] != FanRole::Unsupported &&
                                    local.caps.fan_roles[i] != FanRole::Pump) {
                                    dt_lvls[i] = local.manual_fan_pct;
                                }
                            }
                            if (hw.SetDesktopFanLevels(dt_lvls, err)) {
                                local.max_fan_on = false;
                                local.manual_fan_active = true;
                                manual_fan_levels = dt_lvls;
                                next_fan_keepalive = clock::now() + std::chrono::seconds(25);
                                local.status_msg = L"Desktop fans set to " +
                                                   std::to_wstring(local.manual_fan_pct) + L"% (0x20008/0x32).";
                            } else if (!err.empty()) {
                                local.status_msg = L"Desktop fan write failed: " + err;
                            }
                            dirty_snap = true;
                            break;
                        }
                        hw.EnterSoftwareFanControl(current_profile, local.caps.design.thermal_policy_version, err);
                        auto lvls = FanLevelsForPercent(local.caps.fan_table, local.manual_fan_pct);
                        if (!lvls.empty() && hw.SetFanLevels(lvls, err)) {
                            local.max_fan_on = false;
                            local.manual_fan_active = true;
                            manual_fan_levels = lvls;
                            next_fan_keepalive = clock::now() + std::chrono::seconds(25);
                            wchar_t buf[96];
                            swprintf_s(buf, L"Manual fans set to %u%% (%u RPM, 25s keepalive).",
                                       static_cast<unsigned>(local.manual_fan_pct),
                                       static_cast<unsigned>(lvls[0]) * 100u);
                            local.status_msg = buf;
                        } else if (!err.empty()) {
                            local.status_msg = L"Manual fan failed: " + err;
                        }
                        dirty_snap = true;
                    }
                    break;

                case HwCmdKind::EnableFanCurve:
                    curve_points = cmd.curve_points;
                    SanitizeFanCurve(curve_points);
                    if (cmd.flag) {
                        if (local.bios_ready && local.caps.fan_table.valid()) {
                            OmenHardware hw(bios);
                            hw.EnterSoftwareFanControl(current_profile, local.caps.design.thermal_policy_version, err);
                            local.max_fan_on = false;
                            local.manual_fan_active = false;
                            local.profile_fan_active = false;
                            local.fan_curve_active = true;
                            curve_ctrl.Reset();
                            sw_fan_ctrl.Reset();
                            curve_last_lvls.clear();
                            local.bios_sensors = hw.GetBiosSensors();
                            step_fan_curve(true);
                            wchar_t buf[96];
                            swprintf_s(buf, L"Custom Fan Curve active (%d\u00B0C -> %u%%).",
                                       local.fan_curve_temp_c,
                                       static_cast<unsigned>(local.fan_curve_target_pct));
                            local.status_msg = buf;
                        } else {
                            local.fan_curve_active = false;
                            local.status_msg = L"Elevate as Admin on a BIOS-fan-table device to apply Custom Curve.";
                        }
                    } else {
                        local.fan_curve_active = false;
                        curve_ctrl.Reset();
                        sw_fan_ctrl.Reset();
                        curve_last_lvls.clear();
                        if (local.bios_ready) {
                            if (should_run_profile_auto_fans(current_profile)) {
                                OmenHardware hw(bios);
                                hw.EnterSoftwareFanControl(current_profile, local.caps.design.thermal_policy_version, err);
                                step_fan_curve(true);
                                local.status_msg = L"Custom Fan Curve disabled (Profile Auto active).";
                            } else {
                                OmenHardware hw(bios);
                                hw.SetFanAuto(current_profile, local.caps.design.thermal_policy_version, err);
                                local.status_msg = L"Custom Fan Curve disabled (BIOS Auto restored).";
                            }
                        } else {
                            local.status_msg = L"Custom Fan Curve disabled.";
                        }
                    }
                    dirty_snap = true;
                    break;

                case HwCmdKind::UpdateFanCurve:
                    curve_points = cmd.curve_points;
                    SanitizeFanCurve(curve_points);
                    if (local.fan_curve_active) {
                        curve_ctrl.Reset();
                        step_fan_curve(true);
                        dirty_snap = true;
                    }
                    break;

                case HwCmdKind::UpdateAutomationConfig:
                    auto_cfg = cmd.auto_cfg;
                    auto_exe_list = ParseExeWatchList(auto_cfg.game_boost_exes);
                    if (run_automation(true)) dirty_snap = true;
                    break;

                case HwCmdKind::PowerSourceChanged:
                    local.tel = PollSystemTelemetry(cpu_sampler, nvml, &acpi_thermal);
                    QueryPrimaryDisplayMode(local.disp_info);
                    ++local.static_gen;
                    if (!run_automation(false)) {
                        step_fan_curve(true);
                    }
                    dirty_snap = true;
                    break;

                case HwCmdKind::SystemResumed:
                    // Re-sync EC/BIOS states that HP firmware resets across Modern Standby / Sleep.
                    local.tel = PollSystemTelemetry(cpu_sampler, nvml, &acpi_thermal);
                    QueryPrimaryDisplayMode(local.disp_info);
                    ++local.static_gen;
                    has_last_hw_frame = false;
                    curve_last_lvls.clear();
                    sw_fan_ctrl.Reset();
                    if (local.bios_ready) {
                        OmenHardware hw(bios);
                        // Matches HP Entry.PowerEvent "Heartbeat Extra - Resume" (0x20008 / 0x10).
                        if (hw.SendHeartbeat(local.power_diag.ocp_active, local.power_diag.otp_active, err)) {
                            local.power_diag.has_protection = true;
                        }
                        next_heartbeat = clock::now() + std::chrono::seconds(30);
                        if (anim_cfg.effect == RgbEffect::Static && local.caps.wmi_rgb_zone_count > 0) {
                            hw.WriteFourZoneColorsCached(cached_rgb_buf, local.zone_colors, err);
                            if (local.caps.wmi_backlight_supported) {
                                hw.SetBacklight(local.backlight.enabled, local.backlight.brightness, err);
                            }
                        }
                        apply_profile(current_profile, false);
                    }
                    run_automation(true);
                    dirty_snap = true;
                    break;

                case HwCmdKind::DisplayChanged:
                    QueryPrimaryDisplayMode(local.disp_info);
                    if (local.monitors_scanned) {
                        local.external_monitors = EnumerateExternalMonitors();
                    }
                    ++local.static_gen;
                    dirty_snap = true;
                    break;

                case HwCmdKind::NotifyUserHz:
                    QueryPrimaryDisplayMode(local.disp_info);
                    ++local.static_gen;
                    auto_engine.NotifyUserHz(cmd.u32_val, local.tel.on_ac_power);
                    dirty_snap = true;
                    break;

                case HwCmdKind::ApplyBiosPowerLimits:
                    if (local.bios_ready) {
                        BiosPowerLimits lim = cmd.bios_power;
                        SanitizeBiosPowerLimits(lim, local.caps.design.shipping_adapter_watts,
                                                local.caps.design.two_byte_power_limit_supported);
                        OmenHardware hw(bios);
                        bool use2b = local.caps.design.two_byte_power_limit_supported;
                        std::wstring e1, e2, e3;
                        bool ok1 = hw.SetCpuPowerLimits(
                            lim.pl1_watts, lim.pl2_watts, use2b, e1,
                            IsIntelCpuName(local.sys_info.cpu_name));
                        bool ok2 = hw.SetCpuPl4(lim.pl4_watts, use2b, e2);
                        bool ok3 = hw.SetCpuIccMax(lim.icc_max_amps, e3);
                        local.power_diag = hw.GetPowerDiagnostics();
                        if (ok1 || ok2 || ok3) {
                            manual_pl_override = true;
                            manual_pl1_watts = lim.pl1_watts;
                            power_gov.NotifyManualPowerLimits(lim.pl1_watts, lim.pl2_watts);
                            local.gov_active_pl1 = lim.pl1_watts;
                            wchar_t buf[128];
                            swprintf_s(buf, L"Applied BIOS power limits: PL1 %uW, PL2 %uW, PL4 %uW, IccMax %uA.",
                                       lim.pl1_watts, lim.pl2_watts, lim.pl4_watts, lim.icc_max_amps);
                            local.status_msg = buf;
                        } else {
                            local.status_msg = L"BIOS power limit write failed: " + (e1.empty() ? e2 : e1);
                        }
                        dirty_snap = true;
                    }
                    break;

                case HwCmdKind::ResetBiosPowerLimits:
                    if (local.bios_ready) {
                        manual_pl_override = false;
                        apply_profile(current_profile, sync_win_power);
                        OmenHardware hw(bios);
                        local.power_diag = hw.GetPowerDiagnostics();
                        local.status_msg = L"Stock BIOS power limits reloaded for " +
                                           std::wstring(ThermalProfileName(current_profile)) + L".";
                        dirty_snap = true;
                    }
                    break;

                case HwCmdKind::UpdateAdaptivePowerConfig:
                    adaptive_cfg = cmd.adaptive_power;
                    step_power_governor(true);
                    local.status_msg = adaptive_cfg.enabled
                                           ? (L"Adaptive Power Governor enabled (Surface " +
                                              std::to_wstring(adaptive_cfg.unleashed_surface_temp_c) +
                                              L"\u00B0C, Battery Drain " +
                                              std::to_wstring(adaptive_cfg.max_battery_drain_pct) + L"%).")
                                           : L"Adaptive Power Governor disabled (static profile limits).";
                    dirty_snap = true;
                    break;

                case HwCmdKind::SetLoadLine:
                    if (local.bios_ready && local.caps.load_line_supported) {
                        OmenHardware hw(bios);
                        if (hw.SetLoadLine(cmd.value, local.caps.design.load_line_levels, err)) {
                            local.caps.current_load_line = cmd.value;
                            ++local.static_gen;
                            local.status_msg = L"BIOS CPU Load-Line Calibration set to Level " +
                                               std::to_wstring(cmd.value) + L" / " +
                                               std::to_wstring(local.caps.design.load_line_levels) + L".";
                        } else {
                            local.status_msg = L"Load-Line update failed: " + err;
                        }
                        dirty_snap = true;
                    }
                    break;

                case HwCmdKind::RefreshNvApi: {
                    // Never wake a Hybrid/Optimus dGPU that is sleeping in D3.
                    if (local.tel.nv.sleeping && !local.tel.nv.available) {
                        local.nvapi_queried = true;
                        dirty_snap = true;
                        break;
                    }
                    uint32_t fps = 0;
                    std::wstring nerr;
                    local.nvapi_fps_ok = nvapi.GetMaxFrameRate(fps, nerr);
                    if (local.nvapi_fps_ok) local.nvapi_max_fps = fps;
                    NvGpuClockInfo ci{};
                    if (nvapi.GetClockOffsets(ci, nerr)) {
                        local.nvapi_clocks = ci;
                    }
                    local.nvapi_queried = true;
                    dirty_snap = true;
                    break;
                }

                case HwCmdKind::ToggleEcoFpsCap: {
                    gpu_tuning.eco_fps_cap_enabled = cmd.flag;
                    sync_eco_fps_cap(current_profile);
                    if (gpu_tuning.eco_fps_cap_enabled) {
                        local.status_msg = (current_profile == ThermalProfile::Eco)
                                               ? L"Eco 60 FPS Cap active via NVIDIA DRS (restores when leaving Eco)."
                                               : L"Eco 60 FPS Cap armed (engages automatically in Eco mode).";
                    } else {
                        local.status_msg = L"Eco 60 FPS Cap disabled (NVIDIA Max Frame Rate restored).";
                    }
                    dirty_snap = true;
                    break;
                }

                case HwCmdKind::ApplyGpuClocks: {
                    int core = cmd.int_a;
                    int mem = cmd.int_b;
                    SanitizeGpuClockOffsets(core, mem, -200, 250, -500, 1000);
                    if (nvapi.SetClockOffsets(core, mem, err)) {
                        NvGpuClockInfo after{};
                        std::wstring qerr;
                        if (nvapi.GetClockOffsets(after, qerr)) {
                            local.nvapi_clocks = after;
                        } else {
                            local.nvapi_clocks.available = true;
                            local.nvapi_clocks.editable = true;
                            local.nvapi_clocks.core_offset_mhz = core;
                            local.nvapi_clocks.mem_offset_mhz = mem;
                        }
                        local.nvapi_queried = true;
                        gpu_tuning.core_offset_mhz = local.nvapi_clocks.core_offset_mhz;
                        gpu_tuning.mem_offset_mhz = local.nvapi_clocks.mem_offset_mhz;
                        wchar_t buf[128];
                        swprintf_s(buf, L"NVIDIA GPU P0 clocks applied: Core %+d MHz, Mem %+d MHz.",
                                   local.nvapi_clocks.core_offset_mhz, local.nvapi_clocks.mem_offset_mhz);
                        local.status_msg = buf;
                    } else {
                        local.status_msg = L"GPU clock offset failed: " + err;
                    }
                    dirty_snap = true;
                    break;
                }

                case HwCmdKind::StartCleanCreek:
                    if (local.bios_ready && !local.clean_creek_running) {
                        if (!local.caps.clean_creek_supported && !local.caps.legacy_clean_creek_supported) {
                            local.status_msg = L"CleanCreek reverse-fan cleaning is not supported by this BIOS.";
                            dirty_snap = true;
                            break;
                        }
                        OmenHardware hw(bios);
                        local.tel = PollSystemTelemetry(cpu_sampler, nvml, &acpi_thermal);
                        local.bios_sensors = hw.GetBiosSensors();
                        std::wstring reason;
                        if (!CheckCleanCreekSafety(local.tel.on_ac_power,
                                                   local.tel.cpu_temp_c,
                                                   local.tel.nv.available ? local.tel.nv.temp_c : -1,
                                                   local.bios_sensors.ir_temp_c, reason)) {
                            local.status_msg = L"CleanCreek blocked: " + reason;
                            dirty_snap = true;
                            break;
                        }
                        if (local.caps.clean_creek_supported) {
                            local.max_fan_on = false;
                            local.manual_fan_active = false;
                            local.fan_curve_active = false;
                            SetCleanCreekDirtyFlag(true);
                            if (hw.StartModernCleanCreek(local.caps.fan_count, local.caps.clean_creek_fan_mask, 30, err)) {
                                local.clean_creek_running = true;
                                local.clean_creek_remaining_sec = 15;
                                clean_creek_end = clock::now() + std::chrono::seconds(15);
                                next_cc_tick = clock::now() + std::chrono::seconds(1);
                                local.status_msg = L"CleanCreek reverse-fan dust cleaning running (15s)...";
                            } else {
                                SetCleanCreekDirtyFlag(false);
                                local.status_msg = L"CleanCreek start failed: " + err;
                            }
                        } else if (hw.TriggerLegacyCleanCreek(err)) {
                            local.status_msg = L"Legacy CleanCreek triggered in BIOS.";
                        } else {
                            local.status_msg = L"Legacy CleanCreek failed: " + err;
                        }
                        dirty_snap = true;
                    }
                    break;

                case HwCmdKind::StopCleanCreek:
                    stop_clean_creek(L"CleanCreek stopped; BIOS Auto fans restored.");
                    dirty_snap = true;
                    break;

                case HwCmdKind::ScanMonitors:
                    local.external_monitors = EnumerateExternalMonitors();
                    local.monitors_scanned = true;
                    ++local.static_gen;
                    local.status_msg = local.external_monitors.empty()
                                           ? L"No DDC/CI external monitors detected."
                                           : (L"Detected " + std::to_wstring(local.external_monitors.size()) +
                                              L" DDC/CI external monitor(s).");
                    dirty_snap = true;
                    break;

                case HwCmdKind::SetMonitorBrightness:
                    if (SetExternalMonitorBrightness(cmd.u32_val, cmd.value, err)) {
                        if (cmd.u32_val < local.external_monitors.size()) {
                            local.external_monitors[cmd.u32_val].brightness = cmd.value;
                            ++local.static_gen;
                        }
                        local.status_msg = L"Monitor brightness set to " + std::to_wstring(cmd.value) + L"%.";
                    } else {
                        local.status_msg = err;
                    }
                    dirty_snap = true;
                    break;

                case HwCmdKind::SetMonitorContrast:
                    if (SetExternalMonitorContrast(cmd.u32_val, cmd.value, err)) {
                        if (cmd.u32_val < local.external_monitors.size()) {
                            local.external_monitors[cmd.u32_val].contrast = cmd.value;
                            ++local.static_gen;
                        }
                        local.status_msg = L"Monitor contrast set to " + std::to_wstring(cmd.value) + L"%.";
                    } else {
                        local.status_msg = err;
                    }
                    dirty_snap = true;
                    break;

                case HwCmdKind::SetMonitorVcp:
                    if (SetExternalMonitorVcp(cmd.u32_val, cmd.value, cmd.vcp_val, err)) {
                        if (cmd.u32_val < local.external_monitors.size()) {
                            if (cmd.value == vcp::kColorPreset) {
                                local.external_monitors[cmd.u32_val].preset_code = static_cast<uint8_t>(cmd.vcp_val);
                            } else if (cmd.value == vcp::kInputSource) {
                                local.external_monitors[cmd.u32_val].input_code = static_cast<uint8_t>(cmd.vcp_val);
                            }
                            ++local.static_gen;
                        }
                        local.status_msg = cmd.text.empty() ? L"Monitor setting applied." : cmd.text;
                    } else {
                        local.status_msg = err;
                    }
                    dirty_snap = true;
                    break;

                case HwCmdKind::SetGpuPower:
                    if (local.bios_ready && local.caps.gpu_power_supported) {
                        OmenHardware hw(bios);
                        if (hw.SetGpuPower(cmd.gpu_power, err)) {
                            local.gpu_power = cmd.gpu_power;
                            power_gov.NotifyExternalGpuPower(cmd.gpu_power);
                            // Matches HP PowerControlBase.SetTgpPpabAsync / SetGpuStatus:
                            // BIOS clears concurrent TDP on 0x20008/0x22, so re-apply TPP immediately.
                            if (local.tel.on_ac_power &&
                                (current_profile == ThermalProfile::Performance ||
                                 current_profile == ThermalProfile::Unleashed)) {
                                ProfilePowerTarget pt = ProfilePowerDefaults(
                                    current_profile, local.caps.design.shipping_adapter_watts,
                                    local.caps.design.two_byte_power_limit_supported,
                                    local.caps.design.default_concurrent_tdp);
                                std::wstring terr;
                                if (pt.concurrent_tdp > 0) {
                                    hw.SetConcurrentTdp(pt.concurrent_tdp, terr);
                                }
                            }
                            local.status_msg = L"GPU power budget set to " + cmd.text + L".";
                        } else {
                            local.status_msg = L"GPU power failed: " + err;
                        }
                        dirty_snap = true;
                    }
                    break;

                case HwCmdKind::SetStaticColors: {
                    local.zone_colors = cmd.colors;
                    anim_cfg.base_colors = cmd.colors;
                    if (cmd.flag) {  // stop animation & write static
                        anim_cfg.effect = RgbEffect::Static;
                        has_last_hw_frame = false;
                        if (local.bios_ready && local.caps.wmi_rgb_zone_count > 0) {
                            OmenHardware hw(bios);
                            if (hw.SetFourZoneColors(local.zone_colors, err)) {
                                if (!local.backlight.enabled) {
                                    local.backlight.enabled = true;
                                    if (local.backlight.brightness == 0) local.backlight.brightness = 100;
                                    if (local.caps.wmi_backlight_supported) {
                                        hw.SetBacklight(true, local.backlight.brightness, err);
                                    }
                                }
                                local.status_msg = L"Keyboard colors applied.";
                            } else {
                                local.status_msg = L"RGB write failed: " + err;
                            }
                        } else if (hid_lamp_idx >= 0) {
                            const RgbColor& c = local.zone_colors.zones[0];
                            uint8_t inten = static_cast<uint8_t>((local.backlight.brightness * 255) / 100);
                            SetLampArraySolidColor(hid_devs[hid_lamp_idx], c.r, c.g, c.b, inten, err);
                            local.status_msg = L"Applied color via USB HID LampArray.";
                        }
                    }
                    dirty_snap = true;
                    break;
                }

                case HwCmdKind::SetBacklight: {
                    bool target = cmd.flag;
                    bool was_on = local.backlight.enabled;
                    uint8_t lvl = local.backlight.brightness == 0 ? 100 : local.backlight.brightness;
                    if (local.bios_ready && local.caps.wmi_backlight_supported) {
                        OmenHardware hw(bios);
                        if (!hw.SetBacklight(target, lvl, err)) {
                            local.status_msg = L"Backlight toggle failed: " + err;
                            dirty_snap = true;
                            break;
                        }
                    }
                    local.backlight.enabled = target;
                    if (target && local.backlight.brightness == 0) local.backlight.brightness = lvl;
                    if (!was_on && target) {
                        has_last_hw_frame = false;
                        next_anim = clock::now();
                    }
                    local.status_msg = target ? L"Keyboard backlight ON." : L"Keyboard backlight OFF.";
                    dirty_snap = true;
                    break;
                }

                case HwCmdKind::SetBrightness: {
                    uint8_t pct = std::clamp<uint8_t>(cmd.value, 0, 100);
                    bool was_on = local.backlight.enabled;
                    local.backlight.brightness = pct;
                    local.backlight.enabled = (pct > 0);
                    if (local.bios_ready && local.caps.wmi_backlight_supported) {
                        OmenHardware hw(bios);
                        hw.SetBacklight(local.backlight.enabled, pct, err);
                    } else if (hid_lamp_idx >= 0) {
                        const RgbColor& c = local.zone_colors.zones[0];
                        uint8_t inten = static_cast<uint8_t>((pct * 255) / 100);
                        SetLampArraySolidColor(hid_devs[hid_lamp_idx], c.r, c.g, c.b, inten, err);
                    }
                    if (!was_on && local.backlight.enabled) {
                        has_last_hw_frame = false;
                        next_anim = clock::now();
                    }
                    local.status_msg = L"Keyboard brightness: " + std::to_wstring(pct) + L"%.";
                    dirty_snap = true;
                    break;
                }

                case HwCmdKind::SetIdleBacklight:
                    if (local.bios_ready) {
                        OmenHardware hw(bios);
                        if (hw.SetIdleBacklight(cmd.flag, err)) {
                            local.status_msg = cmd.flag ? L"BIOS keyboard idle auto-off enabled."
                                                        : L"BIOS keyboard idle auto-off disabled.";
                        } else {
                            local.status_msg = L"Idle auto-off failed: " + err;
                        }
                        dirty_snap = true;
                    }
                    break;

                case HwCmdKind::SetAnimEffect:
                    anim_cfg.speed = cmd.value;
                    anim_cfg.reverse = cmd.flag;
                    start_anim(cmd.effect);
                    next_anim = clock::now();
                    dirty_snap = true;
                    break;

                case HwCmdKind::UpdateAnimParams:
                    anim_cfg.speed = cmd.value;
                    anim_cfg.reverse = cmd.flag;
                    break;

                case HwCmdKind::ApplyGpuMode:
                    if (local.bios_ready && cmd.gpu_mode != GpuMode::Unknown) {
                        OmenHardware hw(bios);
                        bool ok = hw.SetGpuMode(cmd.gpu_mode, false, false, err);
                        if (ok) {
                            local.current_gpu_mode = cmd.gpu_mode;
                            local.status_msg = L"GPU mode staged to " +
                                               std::wstring(GpuModeName(cmd.gpu_mode)) + L" (reboot required).";
                        } else {
                            local.status_msg = L"GPU mode switch failed: " + err;
                        }
                        {
                            std::lock_guard<std::mutex> lk(st->snap_mtx);
                            st->gpu_result_ok = ok;
                            st->gpu_result_msg = ok ? L"" : err;
                            CopySnapshot(st->shared_snap, local);
                        }
                        if (st->hwnd) PostMessageW(st->hwnd, WM_APP_GPU_RESULT, 0, 0);
                    }
                    break;

                case HwCmdKind::ToggleAutoStart: {
                    bool target = cmd.flag;
                    if (SetAutoStartTask(target, cmd.text, err)) {
                        local.autostart_enabled = target;
                        local.status_msg = target ? L"Elevated logon startup enabled (starts silently in tray)."
                                                  : L"Elevated logon startup removed.";
                    } else {
                        local.status_msg = err;
                    }
                    dirty_snap = true;
                    break;
                }

                case HwCmdKind::ToggleOfficialHub: {
                    bool disable = cmd.flag;
                    bool ok = disable ? DisableOfficialOmenHub(err) : RestoreOfficialOmenHub(err);
                    local.hub_status = QueryOfficialHubStatus();
                    ++local.static_gen;
                    if (ok) {
                        local.status_msg = disable
                                               ? L"Official OMEN Gaming Hub disabled (cleanly reversible anytime)."
                                               : L"Official OMEN Gaming Hub services & tasks cleanly restored.";
                    } else {
                        local.status_msg = err;
                    }
                    dirty_snap = true;
                    break;
                }
            }
        }

        auto now = clock::now();

        // 2. Step RGB animation frame if due (paused while keyboard backlight is off!)
        if (anim_cfg.effect != RgbEffect::Static && local.backlight.enabled && now >= next_anim) {
            LARGE_INTEGER ctr{};
            QueryPerformanceCounter(&ctr);
            double elapsed = static_cast<double>(ctr.QuadPart - anim_start.QuadPart) /
                             static_cast<double>(anim_freq.QuadPart);

            anim_cfg.base_colors = local.zone_colors;
            anim_cfg.thermal_temp_c = local.last_temp_c;
            FourZoneColors frame = EvaluateRgbAnimation(anim_cfg, elapsed);

            const bool use_wmi_rgb = local.bios_ready && local.caps.wmi_rgb_zone_count > 0;
            const uint8_t active_zones = (use_wmi_rgb && local.caps.wmi_rgb_zone_count == 4) ? 4u : 1u;
            if (!has_last_hw_frame || !RgbFramesEqualForZoneCount(frame, last_hw_frame, active_zones)) {
                std::wstring err;
                if (use_wmi_rgb) {
                    OmenHardware hw(bios);
                    hw.WriteFourZoneColorsCached(cached_rgb_buf, frame, err);
                } else if (hid_lamp_idx >= 0) {
                    uint8_t inten = static_cast<uint8_t>((local.backlight.brightness * 255) / 100);
                    SetLampArraySolidColor(hid_devs[hid_lamp_idx],
                                           frame.zones[0].r, frame.zones[0].g, frame.zones[0].b, inten, err);
                }
                last_hw_frame = frame;
                has_last_hw_frame = true;
            }

            {
                std::lock_guard<std::mutex> lk(st->snap_mtx);
                st->shared_anim_frame = frame;
            }
            int pg = st->ui_page.load(std::memory_order_relaxed);
            if (st->ui_visible.load(std::memory_order_relaxed) && (pg == 0 || pg == 2) && st->hwnd) {
                PostMessageW(st->hwnd, WM_APP_ANIM_FRAME, 0, 0);
            }

            int step_ms = use_wmi_rgb ? 66 : 40;
            next_anim = now + std::chrono::milliseconds(step_ms);
        }

        // 3. Periodic telemetry poll (throttles heavy ACPI BIOS calls when hidden or not needed!)
        if (now >= next_telemetry) {
            local.tel = PollSystemTelemetry(cpu_sampler, nvml, &acpi_thermal);

            bool vis = st->ui_visible.load(std::memory_order_relaxed);
            int pg = st->ui_page.load(std::memory_order_relaxed);
            bool hud_on = st->hud_enabled.load(std::memory_order_relaxed);
            if (local.bios_ready) {
                OmenHardware hw(bios);
                std::wstring err;
                if ((vis && (pg == 0 || pg == 1)) || hud_on) {
                    hw.GetFanSpeeds(local.fan_rpms, err, local.caps.fan_count);
                }
                const uint8_t ir_bit = local.caps.design.use_board_sensor_as_ir
                                           ? bios_sensor_mask::kAmbient
                                           : bios_sensor_mask::kIr;
                const bool need_full_sensors = (vis && pg == 1);
                const bool bg_gov_sensor_due =
                    adaptive_cfg.enabled && local.tel.on_ac_power && now >= next_bg_bios_sensors;
                const bool need_ir_sensor =
                    local.fan_curve_active ||
                    local.profile_fan_active ||
                    (!local.tel.nv.available && local.tel.cpu_temp_c < 0 && anim_cfg.effect == RgbEffect::ThermalVitals);
                if (need_full_sensors) {
                    hw.PollBiosSensors(local.bios_sensors, bios_sensor_mask::kAll);
                    next_bg_bios_sensors = now + std::chrono::seconds(30);
                } else if (bg_gov_sensor_due) {
                    uint8_t gov_mask = static_cast<uint8_t>(
                        ir_bit | bios_sensor_mask::kPch |
                        (IsIntelCpuName(local.sys_info.cpu_name) ? bios_sensor_mask::kVrm : 0u));
                    hw.PollBiosSensors(local.bios_sensors, gov_mask);
                    next_bg_bios_sensors = now + std::chrono::seconds(30);
                } else if (need_ir_sensor) {
                    hw.PollBiosSensors(local.bios_sensors, ir_bit);
                }
                if (vis && pg == 1) {
                    local.power_diag = hw.GetPowerDiagnostics();
                }
            }

            {
                auto sr = ResolveFanCurveSensor(
                    local.tel.cpu_temp_c,
                    local.tel.nv.available ? local.tel.nv.temp_c : -1,
                    local.bios_sensors.ir_temp_c,
                    local.bios_sensors.pch_temp_c,
                    local.bios_sensors.vrm_temp_c);
                local.fan_curve_has_cpu = sr.has_cpu_temp;
                local.fan_curve_source = sr.source_label;
                if (sr.temp_c > 0) local.last_temp_c = sr.temp_c;
            }

            if (local.fan_curve_active || local.profile_fan_active || should_run_profile_auto_fans(current_profile)) {
                step_fan_curve(false);
            }
            step_power_governor(false);
            if (pending_eco_fps_sync && local.tel.nv.available) {
                sync_eco_fps_cap(current_profile);
            }
            run_automation(false);

            dirty_snap = true;
            next_telemetry = now + std::chrono::milliseconds(2000);
        }

        // 4. CleanCreek 1s safety watchdog & completion timer
        if (local.clean_creek_running && now >= next_cc_tick) {
            local.tel = PollSystemTelemetry(cpu_sampler, nvml, &acpi_thermal);
            if (local.bios_ready) {
                OmenHardware hw(bios);
                local.bios_sensors = hw.GetBiosSensors();
            }
            std::wstring reason;
            if (!CheckCleanCreekSafety(local.tel.on_ac_power,
                                       local.tel.cpu_temp_c,
                                       local.tel.nv.available ? local.tel.nv.temp_c : -1,
                                       local.bios_sensors.ir_temp_c, reason)) {
                stop_clean_creek(L"CleanCreek aborted: " + reason);
            } else if (now >= clean_creek_end) {
                stop_clean_creek(L"CleanCreek complete. Fans restored to BIOS Auto.");
            } else {
                auto rem = std::chrono::duration_cast<std::chrono::seconds>(clean_creek_end - now).count();
                local.clean_creek_remaining_sec = static_cast<int>(std::max<long long>(1, rem));
                next_cc_tick = now + std::chrono::seconds(1);
            }
            dirty_snap = true;
        }

        // 5. Manual fan 25-second BIOS watchdog keepalive
        if (local.bios_ready && local.manual_fan_active && !local.clean_creek_running &&
            !manual_fan_levels.empty() && now >= next_fan_keepalive) {
            OmenHardware hw(bios);
            std::wstring err;
            if (local.caps.desktop_sw_fan_supported) {
                hw.SetDesktopFanLevels(manual_fan_levels, err);
            } else {
                hw.SetFanLevels(manual_fan_levels, err);
            }
            next_fan_keepalive = now + std::chrono::seconds(25);
        }

        // 6. 30-second HP EC watchdog heartbeat (0x20008 / 0x10, matches PowerControlBase.RunHeartbeatLoop)
        if (local.bios_ready && now >= next_heartbeat) {
            OmenHardware hw(bios);
            std::wstring err;
            if (hw.SendHeartbeat(local.power_diag.ocp_active, local.power_diag.otp_active, err)) {
                local.power_diag.has_protection = true;
            }
            next_heartbeat = now + std::chrono::seconds(30);
        }

        if (dirty_snap) {
            publish(true);
        }
    }

    // Safely restore Eco 60 FPS cap, CleanCreek, or BIOS Auto fans when BadOmen shuts down cleanly.
    // Skip NVAPI restore if the dGPU is sleeping in D3cold (startup recovery restores when next awake).
    if (gpu_tuning.eco_fps_cap_active && !(local.tel.nv.sleeping && !local.tel.nv.available)) {
        std::wstring nerr;
        uint32_t restore = IsValidMaxFrameRate(gpu_tuning.saved_pre_eco_fps)
                               ? gpu_tuning.saved_pre_eco_fps : 0u;
        if (nvapi.SetMaxFrameRate(restore, nerr)) {
            gpu_tuning.eco_fps_cap_active = false;
            persist_eco_fps_state();
        }
    }
    if (local.clean_creek_running) {
        stop_clean_creek(L"CleanCreek stopped on exit.");
    } else if (local.bios_ready && (local.fan_curve_active || local.manual_fan_active || local.profile_fan_active)) {
        OmenHardware hw(bios);
        std::wstring err;
        hw.SetFanAuto(current_profile, local.caps.design.thermal_policy_version, err);
    }
}

// ============================================================================
// Background Worker #2: Blocking BIOS Event Watcher (OMEN Key / Fn+P / Fn+F4)
// (0% idle CPU, <1ms latency on Fn+P & OMEN Key!)
// ============================================================================

void BiosEventWorkerMain(AppState* st) {
    if (!IsProcessElevated()) return;
    ComScope com(COINIT_MULTITHREADED);

    HpWmiBios ev_bios;
    std::wstring err;
    if (FAILED(ev_bios.Connect(err))) return;
    if (FAILED(ev_bios.StartEventWatch(err))) return;

    while (!st->stop_workers.load(std::memory_order_acquire)) {
        BiosEvent ev{};
        if (ev_bios.PollEvent(ev, 400)) {
            if (st->hwnd && !st->stop_workers.load(std::memory_order_relaxed)) {
                PostMessageW(st->hwnd, WM_APP_BIOS_EVENT,
                             static_cast<WPARAM>(ev.event_id),
                             static_cast<LPARAM>(ev.event_data));
            }
        }
    }
}

// ============================================================================
// Non-Blocking UI Action Dispatchers
// ============================================================================

void DispatchProfile(AppState& st, ThermalProfile prof) {
    if (!st.ui.bios_ready) {
        SetUiStatusLocal(st, L"Run as Administrator to change BIOS thermal profile.");
        return;
    }
    st.cfg.thermal_profile = prof;
    PersistConfig(st);
    UpdateTrayTooltip(st);
    SetUiStatusLocal(st, L"Switching profile to " + std::wstring(ThermalProfileName(prof)) + L"...");

    HwCmd c{};
    c.kind = HwCmdKind::ApplyProfile;
    c.profile = prof;
    c.flag = st.cfg.sync_win_power;
    EnqueueCmd(st, std::move(c));
}

void DispatchAnimation(AppState& st, RgbEffect eff) {
    st.anim_cfg.effect = eff;
    if (eff == RgbEffect::Static) {
        st.displayed_colors = st.ui.zone_colors;
    }
    PersistConfig(st);
    UpdateTrayTooltip(st);
    RequestRepaint(st);

    HwCmd c{};
    c.kind = HwCmdKind::SetAnimEffect;
    c.effect = eff;
    c.value = st.anim_cfg.speed;
    c.flag = st.anim_cfg.reverse;
    EnqueueCmd(st, std::move(c), true);
}

void DispatchStaticPalette(AppState& st, bool stop_anim) {
    if (stop_anim) st.anim_cfg.effect = RgbEffect::Static;
    st.displayed_colors = st.ui.zone_colors;
    PersistConfig(st);
    RequestRepaint(st);

    HwCmd c{};
    c.kind = HwCmdKind::SetStaticColors;
    c.colors = st.ui.zone_colors;
    c.flag = stop_anim;
    EnqueueCmd(st, std::move(c), true);
}

void ApplyDisplayHzAction(AppState& st, uint32_t hz) {
    std::wstring err;
    if (SetPrimaryDisplayRefreshRate(hz, err)) {
        QueryPrimaryDisplayMode(st.ui.disp_info);
        HwCmd c{};
        c.kind = HwCmdKind::NotifyUserHz;
        c.u32_val = hz;
        EnqueueCmd(st, std::move(c), true);
        SetUiStatusLocal(st, L"Display refresh rate switched to " + std::to_wstring(hz) + L" Hz.");
    } else {
        SetUiStatusLocal(st, L"Display Hz switch failed: " + err);
    }
}

void DispatchAutomationConfig(AppState& st) {
    PersistConfig(st);
    HwCmd c{};
    c.kind = HwCmdKind::UpdateAutomationConfig;
    c.auto_cfg = st.cfg.automation;
    EnqueueCmd(st, std::move(c), true);
}

void DispatchFanCurveEnabled(AppState& st, bool enable) {
    st.cfg.fan_curve_enabled = enable;
    st.ui.fan_curve_active = enable && st.ui.bios_ready && st.ui.caps.fan_table.valid();
    if (enable) {
        st.ui.max_fan_on = false;
        st.ui.manual_fan_active = false;
    }
    PersistConfig(st);
    RequestRepaint(st);

    HwCmd c{};
    c.kind = HwCmdKind::EnableFanCurve;
    c.flag = enable;
    c.curve_points = st.cfg.fan_curve_points;
    EnqueueCmd(st, std::move(c), true);
}

void DispatchFanCurvePoints(AppState& st, bool persist) {
    if (persist) PersistConfig(st);
    HwCmd c{};
    c.kind = HwCmdKind::UpdateFanCurve;
    c.curve_points = st.cfg.fan_curve_points;
    EnqueueCmd(st, std::move(c), true);
}

void PickAndAddGameExe(AppState& st) {
    wchar_t file_buf[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = st.hwnd;
    ofn.lpstrFilter = L"Executables (*.exe)\0*.exe\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Select Game Executable for Auto-Boost";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        if (AddExeToWatchList(st.cfg.automation.game_boost_exes, file_buf)) {
            DispatchAutomationConfig(st);
            SetUiStatusLocal(st, L"Added game executable to Game Auto-Boost watch list.");
        } else {
            SetUiStatusLocal(st, L"Executable is already in the Game Auto-Boost watch list.");
        }
    }
}

void PickZoneColor(AppState& st, size_t zone_idx) {
    if (zone_idx >= 4) return;
    const RgbColor& cur = st.ui.zone_colors.zones[zone_idx];
    CHOOSECOLORW cc{};
    cc.lStructSize = sizeof(cc);
    cc.hwndOwner = st.hwnd;
    cc.rgbResult = RGB(cur.r, cur.g, cur.b);
    cc.lpCustColors = st.custom_colors;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;

    if (ChooseColorW(&cc)) {
        st.ui.zone_colors.zones[zone_idx] = {
            GetRValue(cc.rgbResult),
            GetGValue(cc.rgbResult),
            GetBValue(cc.rgbResult),
        };
        if (st.ui.caps.wmi_rgb_zone_count == 1 || (!st.ui.bios_ready && st.ui.has_hid_lamp)) {
            st.ui.zone_colors.zones.fill(st.ui.zone_colors.zones[zone_idx]);
        }
        bool keep_anim = (st.anim_cfg.effect == RgbEffect::Breathing || st.anim_cfg.effect == RgbEffect::Scanner);
        DispatchStaticPalette(st, !keep_anim);
    }
}

void ApplyPresetAction(AppState& st, int idx) {
    if (idx == 0) st.ui.zone_colors.zones = {{{255, 0, 0}, {15, 211, 250}, {132, 250, 15}, {250, 15, 132}}};
    else if (idx == 1) st.ui.zone_colors.zones.fill({230, 32, 46});
    else if (idx == 2) st.ui.zone_colors.zones = {{{0, 240, 255}, {0, 140, 255}, {120, 40, 255}, {255, 20, 147}}};
    else if (idx == 3) st.ui.zone_colors.zones = {{{255, 113, 206}, {1, 205, 254}, {185, 103, 255}, {5, 255, 161}}};
    else if (idx == 4) st.ui.zone_colors.zones.fill({255, 255, 255});
    else if (idx == 5) st.ui.zone_colors.zones.fill(st.ui.zone_colors.zones[2]);
    DispatchStaticPalette(st, true);
}

void ApplyGpuModeAction(AppState& st) {
    if (!st.ui.bios_ready || st.selected_gpu_mode == GpuMode::Unknown) return;
    if (st.selected_gpu_mode == st.ui.current_gpu_mode) {
        SetUiStatusLocal(st, L"GPU mode is already " + std::wstring(GpuModeName(st.ui.current_gpu_mode)) + L".");
        return;
    }

    std::wstring prompt = L"Switch BIOS GPU mode from " +
                          std::wstring(GpuModeName(st.ui.current_gpu_mode)) + L" to " +
                          std::wstring(GpuModeName(st.selected_gpu_mode)) +
                          L"?\n\nA system reboot is required for the BIOS MUX switch to take effect.";
    if (MessageBoxW(st.hwnd, prompt.c_str(), L"Confirm GPU Mode Switch",
                    MB_YESNO | MB_ICONQUESTION) != IDYES) {
        return;
    }

    SetUiStatusLocal(st, L"Writing GPU MUX mode to BIOS...");
    HwCmd c{};
    c.kind = HwCmdKind::ApplyGpuMode;
    c.gpu_mode = st.selected_gpu_mode;
    EnqueueCmd(st, std::move(c));
}

void ApplyMainBackdrop(AppState& st) {
    if (!st.hwnd) return;
    st.main_acrylic = ApplyWindowTranslucency(st.hwnd, st.cfg.translucent_ui, 238);
    if (st.main_acrylic) {
        COLORREF none_col = 0xFFFFFFFEu;  // DWMWA_COLOR_NONE
        DwmSetWindowAttribute(st.hwnd, 35 /*DWMWA_CAPTION_COLOR*/, &none_col, sizeof(none_col));
    } else {
        COLORREF caption = RGB(19, 21, 28);
        DwmSetWindowAttribute(st.hwnd, 35 /*DWMWA_CAPTION_COLOR*/, &caption, sizeof(caption));
    }
    st.canvas.DiscardTarget();
    RequestRepaint(st);
}

void RelaunchElevated(AppState& st) {
    wchar_t exe_path[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, exe_path, MAX_PATH) == 0) return;

    PersistConfig(st);
    UnregisterTrayIcon(st);
    if (st.instance_mutex) {
        CloseHandle(st.instance_mutex);
        st.instance_mutex = nullptr;
    }

    HINSTANCE res = ShellExecuteW(st.hwnd, L"runas", exe_path, L"--replace", nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(res) > 32) {
        QuitApp(st);
    } else {
        st.instance_mutex = CreateMutexW(nullptr, FALSE, kMutexName);
        RegisterTrayIcon(st);
        SetUiStatusLocal(st, L"Administrator elevation cancelled.");
    }
}

// ============================================================================
// Floating Translucent Fn+P Quick Performance Profile Switcher Overlay (OSD)
// ============================================================================

void RenderOsdFrame(AppState& st, HDC paint_dc) {
    if (!st.osd_hwnd || !st.osd_visible) return;
    if (!st.osd_canvas_ready) {
        st.osd_canvas_ready = st.osd_canvas.Initialize();
        if (!st.osd_canvas_ready) return;
    }

    RECT rc{};
    GetClientRect(st.osd_hwnd, &rc);
    float W = static_cast<float>(rc.right - rc.left) * 96.0f / static_cast<float>(st.osd_dpi);
    float H = static_cast<float>(rc.bottom - rc.top) * 96.0f / static_cast<float>(st.osd_dpi);
    if (W < 100.0f || H < 60.0f) return;

    if (!st.osd_canvas.BeginFrame(st.osd_hwnd, paint_dc, static_cast<float>(st.osd_dpi), st.osd_acrylic)) return;

    auto& c = st.osd_canvas;
    auto slots = GetProfileSlots(st.ui);
    int sel = std::clamp(st.osd_selected_idx, 0, 3);
    UiColor sel_acc = palette::Hex(slots[sel].accent_hex);

    if (st.osd_acrylic) {
        c.Clear({0.04f, 0.05f, 0.08f, 0.42f});
    } else {
        c.Clear(palette::Hex(0x10121A));
    }
    c.StrokeRoundRect(MakeRect(0.75f, 0.75f, W - 0.75f, H - 0.75f), 10.0f,
                      palette::Hex(0x3D4660, st.osd_acrylic ? 0.75f : 1.0f), 1.4f);
    c.FillRect(MakeRect(14.0f, 0.0f, W - 14.0f, 2.5f), sel_acc);

    c.DrawOmenDiamond(26.0f, 21.0f, 7.5f);
    c.DrawTextStr(L"PERFORMANCE PROFILE", MakeRect(42.0f, 11.0f, 260.0f, 31.0f),
                  FontRole::Section, palette::Hex(palette::kTextPrimary));

    std::wstring hint = st.osd_dirty
                            ? (L"Applying " + std::wstring(slots[sel].name) + L" \u2022 Fn+P to cycle")
                            : L"Press Fn+P again to switch \u2022 Click to select";
    c.DrawTextStr(hint, MakeRect(240.0f, 11.0f, W - 16.0f, 31.0f),
                  FontRole::Small, palette::Hex(st.osd_dirty ? palette::kTextPrimary : palette::kTextMuted),
                  TextAlign::Trailing);

    float gap = 10.0f;
    float tw = (W - 32.0f - gap * 3.0f) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        float tx = 16.0f + i * (tw + gap);
        int id = ID_OSD_SLOT_BASE + i;
        bool is_sel = (i == sel);
        bool is_cur = (slots[i].profile == st.cfg.thermal_profile);
        std::wstring sub = slots[i].osd_tag;
        if (is_cur && !is_sel) sub = L"Current";
        else if (is_sel && st.osd_dirty) sub = L"Switching...";

        c.DrawModeCard(id, MakeRect(tx, 40.0f, tx + tw, H - 22.0f),
                       slots[i].name, sub,
                       is_sel, st.osd_hovered_id == id, true,
                       palette::Hex(slots[i].accent_hex));
    }

    ULONGLONG now = GetTickCount64();
    float frac = 0.0f;
    if (st.osd_deadline_ms > now && st.osd_duration_ms > 0) {
        frac = std::clamp(static_cast<float>(st.osd_deadline_ms - now) /
                              static_cast<float>(st.osd_duration_ms),
                          0.0f, 1.0f);
    }
    UiRect bar_bg = MakeRect(16.0f, H - 12.0f, W - 16.0f, H - 8.0f);
    c.FillRoundRect(bar_bg, 2.0f, palette::Hex(0x222737));
    if (frac > 0.01f) {
        c.FillRoundRect(MakeRect(bar_bg.left, bar_bg.top,
                                 bar_bg.left + (bar_bg.right - bar_bg.left) * frac, bar_bg.bottom),
                        2.0f, sel_acc);
    }

    c.EndFrame();
}

void CloseOsd(AppState& st) {
    if (!st.osd_visible) return;
    st.osd_visible = false;
    st.osd_dirty = false;
    st.osd_hovered_id = ID_NONE;
    if (st.hwnd) KillTimer(st.hwnd, kTimerOsdTick);
    if (st.osd_hwnd) ShowWindow(st.osd_hwnd, SW_HIDE);
    st.osd_canvas.DiscardTarget();
    if (st.hwnd && !IsWindowVisible(st.hwnd)) {
        SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
    }
}

void CommitAndCloseOsd(AppState& st, int slot_idx) {
    auto slots = GetProfileSlots(st.ui);
    int idx = std::clamp(slot_idx, 0, 3);
    ThermalProfile target = slots[idx].profile;
    CloseOsd(st);
    if (st.ui.bios_ready) {
        DispatchProfile(st, target);
    } else {
        st.cfg.thermal_profile = target;
        PersistConfig(st);
        UpdateTrayTooltip(st);
        SetUiStatusLocal(st, L"Selected " + std::wstring(ThermalProfileName(target)) +
                                 L" (preview; elevate as Admin to apply to BIOS).");
    }
}

LRESULT CALLBACK OsdWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<AppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = reinterpret_cast<AppState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            DWORD round_pref = 2 /*DWMWCP_ROUND*/;
            DwmSetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &round_pref, sizeof(round_pref));
            st->osd_acrylic = ApplyWindowTranslucency(hwnd, st->cfg.translucent_ui, 220);
            return 0;
        }
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            if (st) RenderOsdFrame(*st, hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (st && st->osd_visible) {
                float dx = static_cast<float>(GET_X_LPARAM(lp)) * 96.0f / static_cast<float>(st->osd_dpi);
                float dy = static_cast<float>(GET_Y_LPARAM(lp)) * 96.0f / static_cast<float>(st->osd_dpi);
                int hit = st->osd_canvas.HitTest(dx, dy);
                if (hit != st->osd_hovered_id) {
                    st->osd_hovered_id = hit;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }
        case WM_SETCURSOR: {
            if (st && LOWORD(lp) == HTCLIENT) {
                SetCursor(LoadCursorW(nullptr, st->osd_hovered_id != ID_NONE ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        }
        case WM_LBUTTONDOWN: {
            if (st && st->osd_visible) {
                float dx = static_cast<float>(GET_X_LPARAM(lp)) * 96.0f / static_cast<float>(st->osd_dpi);
                float dy = static_cast<float>(GET_Y_LPARAM(lp)) * 96.0f / static_cast<float>(st->osd_dpi);
                int hit = st->osd_canvas.HitTest(dx, dy);
                if (hit >= ID_OSD_SLOT_BASE && hit < ID_OSD_SLOT_BASE + 4) {
                    CommitAndCloseOsd(*st, hit - ID_OSD_SLOT_BASE);
                }
            }
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void EnsureOsdWindow(AppState& st) {
    if (st.osd_hwnd) return;
    st.osd_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kOsdWindowClass, L"BadOmen Quick Switcher",
        WS_POPUP,
        0, 0, 100, 100,
        nullptr, nullptr, st.hinst, &st);
}

void TriggerFnPOsd(AppState& st) {
    EnsureOsdWindow(st);
    if (!st.osd_hwnd) return;

    auto slots = GetProfileSlots(st.ui);
    if (!st.osd_visible) {
        int cur_idx = 1;
        for (int i = 0; i < 4; ++i) {
            if (slots[i].profile == st.cfg.thermal_profile) { cur_idx = i; break; }
        }
        st.osd_selected_idx = cur_idx;
        st.osd_dirty = false;
        st.osd_hovered_id = ID_NONE;
        st.osd_duration_ms = kOsdFirstShowMs;
        st.osd_deadline_ms = GetTickCount64() + st.osd_duration_ms;

        RECT wa{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        st.osd_dpi = GetDpiForWindow(st.osd_hwnd);
        if (st.osd_dpi == 0) st.osd_dpi = st.dpi;
        int w_px = MulDiv(static_cast<int>(kOsdWidthDip), static_cast<int>(st.osd_dpi), 96);
        int h_px = MulDiv(static_cast<int>(kOsdHeightDip), static_cast<int>(st.osd_dpi), 96);
        int margin_b = MulDiv(52, static_cast<int>(st.osd_dpi), 96);
        int x_px = wa.left + ((wa.right - wa.left) - w_px) / 2;
        int y_px = wa.bottom - h_px - margin_b;

        SetWindowPos(st.osd_hwnd, HWND_TOPMOST, x_px, y_px, w_px, h_px, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        st.osd_acrylic = ApplyWindowTranslucency(st.osd_hwnd, st.cfg.translucent_ui, 220);
        st.osd_canvas.Resize(static_cast<UINT>(w_px), static_cast<UINT>(h_px));
        st.osd_visible = true;
        SetTimer(st.hwnd, kTimerOsdTick, 33, nullptr);
    } else {
        st.osd_selected_idx = (st.osd_selected_idx + 1) % 4;
        st.osd_dirty = true;
        st.osd_duration_ms = kOsdCycleCommitMs;
        st.osd_deadline_ms = GetTickCount64() + st.osd_duration_ms;
    }

    InvalidateRect(st.osd_hwnd, nullptr, FALSE);
}

void StepOsdTimer(AppState& st) {
    if (!st.osd_visible) {
        KillTimer(st.hwnd, kTimerOsdTick);
        return;
    }
    if (GetTickCount64() >= st.osd_deadline_ms) {
        if (st.osd_dirty) CommitAndCloseOsd(st, st.osd_selected_idx);
        else CloseOsd(st);
        return;
    }
    if (st.osd_hwnd) InvalidateRect(st.osd_hwnd, nullptr, FALSE);
}

// ============================================================================
// Floating Always-on-Top Click-Through Vitals HUD (Per-Pixel Alpha Pill)
// ============================================================================

LRESULT CALLBACK HudWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void EnsureHudWindow(AppState& st) {
    if (st.hud_hwnd) return;
    st.hud_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED,
        kHudWindowClass, L"BadOmen Vitals HUD",
        WS_POPUP,
        0, 0, 10, 10,
        nullptr, nullptr, st.hinst, nullptr);
}

void HideHud(AppState& st) {
    st.hud_enabled.store(false, std::memory_order_relaxed);
    st.last_hud_key.clear();
    if (!st.hud_visible) return;
    st.hud_visible = false;
    if (st.hud_hwnd) ShowWindow(st.hud_hwnd, SW_HIDE);
    st.hud_canvas.DiscardTarget();
    if (st.hwnd && !IsWindowVisible(st.hwnd)) {
        SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
    }
}

void UpdateVitalsHud(AppState& st) {
    if (!st.cfg.vitals_hud_enabled) {
        HideHud(st);
        return;
    }
    EnsureHudWindow(st);
    if (!st.hud_hwnd) return;
    if (!st.hud_canvas_ready) {
        st.hud_canvas_ready = st.hud_canvas.Initialize();
        if (!st.hud_canvas_ready) return;
    }

    st.hud_enabled.store(true, std::memory_order_relaxed);
    const auto& u = st.ui;
    uint32_t max_rpm = 0;
    for (uint32_t r : u.fan_rpms) max_rpm = std::max(max_rpm, r);
    const bool show_fan = !u.fan_rpms.empty();
    const bool show_cpu_t = (u.tel.cpu_temp_c > 0);

    const float W = (show_fan ? 436.0f : 356.0f) + (show_cpu_t ? 34.0f : 0.0f);
    const float H = 36.0f;

    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    st.hud_dpi = GetDpiForWindow(st.hud_hwnd);
    if (st.hud_dpi == 0) st.hud_dpi = st.dpi;
    int w_px = MulDiv(static_cast<int>(W), static_cast<int>(st.hud_dpi), 96);
    int h_px = MulDiv(static_cast<int>(H), static_cast<int>(st.hud_dpi), 96);
    int pad_px = MulDiv(14, static_cast<int>(st.hud_dpi), 96);

    uint8_t corner = std::clamp<uint8_t>(st.cfg.vitals_hud_corner, 0, 3);
    int x_px = (corner == 0 || corner == 2) ? (wa.left + pad_px) : (wa.right - w_px - pad_px);
    int y_px = (corner == 0 || corner == 1) ? (wa.top + pad_px) : (wa.bottom - h_px - pad_px);

    int cpu_i = static_cast<int>(std::round(std::max(0.0, u.tel.cpu_usage_pct)));
    std::wstring cval = std::to_wstring(cpu_i) + L"%";
    if (show_cpu_t) cval += L" " + std::to_wstring(u.tel.cpu_temp_c) + L"\u00B0C";

    const wchar_t* g_tag = L"GPU";
    std::wstring gval;
    UiColor gcol = palette::Hex(palette::kTextMuted);
    if (u.tel.nv.available && u.tel.nv.temp_c > 0) {
        gval = std::to_wstring(u.tel.nv.temp_c) + L"\u00B0C";
        if (u.tel.nv.power_watts >= 1.0) {
            gval += L" " + std::to_wstring(static_cast<int>(std::round(u.tel.nv.power_watts))) + L"W";
        }
        gcol = palette::FromRgb(TemperatureToColor(u.tel.nv.temp_c));
    } else if (u.bios_sensors.ir_temp_c > 0) {
        g_tag = L"SYS";
        gval = std::to_wstring(u.bios_sensors.ir_temp_c) + L"\u00B0C";
        gcol = palette::FromRgb(TemperatureToColor(u.bios_sensors.ir_temp_c));
    } else {
        gval = L"Idle";
    }

    std::wstring rval = std::to_wstring(u.tel.ram_load_pct) + L"%";
    std::wstring fval = show_fan ? std::to_wstring(max_rpm) : L"";
    UiColor fcol = u.max_fan_on ? palette::Hex(palette::kAccentGlow)
                                : (u.fan_curve_active ? palette::Hex(palette::kAmber)
                                                      : palette::Hex(palette::kGreen));

    // Active profile pill badge on right edge
    const wchar_t* ptag = L"BAL";
    UiColor pcol = palette::Hex(palette::kCyan);
    switch (st.cfg.thermal_profile) {
        case ThermalProfile::Eco:         ptag = L"ECO";  pcol = palette::Hex(palette::kGreen); break;
        case ThermalProfile::Cool:        ptag = L"COOL"; pcol = palette::Hex(palette::kCyan); break;
        case ThermalProfile::Performance: ptag = L"PERF"; pcol = palette::Hex(palette::kAmber); break;
        case ThermalProfile::Unleashed:   ptag = L"UNL";  pcol = palette::Hex(palette::kAccentGlow); break;
        default: break;
    }

    std::wstring hud_key = cval + L"|" + g_tag + gval + L"|" + rval + L"|" + fval +
                           (u.max_fan_on ? L"M" : (u.fan_curve_active ? L"C" : L"A")) +
                           L"|" + ptag + L"|" + std::to_wstring(corner) +
                           L"|" + std::to_wstring(st.hud_dpi) + L"|" +
                           std::to_wstring(x_px) + L"," + std::to_wstring(y_px);
    if (st.hud_visible && hud_key == st.last_hud_key) {
        return;
    }
    st.last_hud_key = std::move(hud_key);

    if (!st.hud_canvas.BeginFrameOffscreen(w_px, h_px, static_cast<float>(st.hud_dpi))) return;
    auto& c = st.hud_canvas;
    c.Clear({0.0f, 0.0f, 0.0f, 0.0f});

    // Sleek dark translucent glass pill with crisp rounded border
    UiRect pill = MakeRect(0.75f, 0.75f, W - 0.75f, H - 0.75f);
    c.FillRoundRect(pill, 11.0f, {0.06f, 0.07f, 0.11f, 0.86f});
    c.StrokeRoundRect(pill, 11.0f, {0.26f, 0.30f, 0.42f, 0.90f}, 1.2f);

    // OMEN diamond emblem
    c.DrawOmenDiamond(18.0f, H * 0.5f, 6.5f);
    c.DrawLine(31.0f, 9.0f, 31.0f, H - 9.0f, palette::Hex(palette::kBorder, 0.85f), 1.0f);

    float cx = 38.0f;
    auto draw_metric = [&](const wchar_t* tag, const std::wstring& val, UiColor val_col, float width) {
        c.DrawTextStr(tag, MakeRect(cx, 0.0f, cx + 28.0f, H),
                      FontRole::Small, palette::Hex(palette::kTextDim));
        c.DrawTextStr(val, MakeRect(cx + 27.0f, 0.0f, cx + width, H),
                      FontRole::SmallBold, val_col);
        cx += width;
    };

    draw_metric(L"CPU", cval,
                show_cpu_t ? palette::FromRgb(TemperatureToColor(u.tel.cpu_temp_c)) : palette::Hex(palette::kCyan),
                show_cpu_t ? 100.0f : 66.0f);
    draw_metric(g_tag, gval, gcol, 104.0f);
    draw_metric(L"RAM", rval, palette::Hex(0xC084FC), 68.0f);
    if (show_fan) {
        draw_metric(L"FAN", fval, fcol, 78.0f);
    }
    UiRect badge = MakeRect(W - 62.0f, 7.0f, W - 10.0f, H - 7.0f);
    c.FillRoundRect(badge, 6.0f, {pcol.r, pcol.g, pcol.b, 0.22f});
    c.StrokeRoundRect(badge, 6.0f, pcol, 1.1f);
    c.DrawTextStr(ptag, badge, FontRole::SmallBold, palette::Hex(0xFFFFFF), TextAlign::Center);

    if (c.EndFrameLayered(st.hud_hwnd, x_px, y_px, 255)) {
        if (!st.hud_visible) {
            SetWindowPos(st.hud_hwnd, HWND_TOPMOST, x_px, y_px, w_px, h_px,
                         SWP_NOACTIVATE | SWP_SHOWWINDOW);
            st.hud_visible = true;
        }
    }
}

void ToggleVitalsHud(AppState& st, bool enable) {
    st.cfg.vitals_hud_enabled = enable;
    st.hud_enabled.store(enable, std::memory_order_relaxed);
    PersistConfig(st);
    if (enable) {
        UpdateVitalsHud(st);
        SetUiStatusLocal(st, L"Floating always-on-top Vitals HUD enabled.");
    } else {
        HideHud(st);
        SetUiStatusLocal(st, L"Floating Vitals HUD hidden.");
    }
}

// ============================================================================
// Tray Right-Click Context Menu
// ============================================================================

void ShowTrayContextMenu(AppState& st) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING, IDM_TRAY_OPEN, L"Open BadOmen");
    SetMenuDefaultItem(menu, IDM_TRAY_OPEN, FALSE);
    AppendMenuW(menu, MF_STRING, IDM_TRAY_FNP_OSD, L"Quick Profile Switcher (Fn+P)");
    AppendMenuW(menu, MF_STRING | (st.cfg.vitals_hud_enabled ? MF_CHECKED : 0u),
                IDM_TRAY_HUD_TOGGLE, L"Floating Vitals HUD");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    HMENU sub_perf = CreatePopupMenu();
    auto slots = GetProfileSlots(st.ui);
    for (int i = 0; i < 4; ++i) {
        UINT flags = MF_STRING | (st.ui.bios_ready ? 0u : MF_GRAYED) |
                     (st.cfg.thermal_profile == slots[i].profile ? MF_CHECKED : 0u);
        AppendMenuW(sub_perf, flags, IDM_TRAY_PERF_SLOT_BASE + static_cast<UINT>(i), slots[i].name);
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub_perf), L"Performance Profile");

    HMENU sub_fan = CreatePopupMenu();
    AppendMenuW(sub_fan, MF_STRING | (st.ui.bios_ready ? 0u : MF_GRAYED) |
                             (!st.ui.max_fan_on && !st.ui.manual_fan_active && !st.ui.fan_curve_active ? MF_CHECKED : 0u),
                IDM_TRAY_FAN_AUTO, L"BIOS Auto");
    AppendMenuW(sub_fan, MF_STRING | ((st.ui.bios_ready && st.ui.caps.max_fan_supported) ? 0u : MF_GRAYED) |
                             (st.ui.max_fan_on ? MF_CHECKED : 0u),
                IDM_TRAY_FAN_MAX, L"Max Fan");
    AppendMenuW(sub_fan, MF_STRING | ((st.ui.bios_ready && st.ui.caps.fan_table.valid()) ? 0u : MF_GRAYED) |
                             (st.ui.fan_curve_active ? MF_CHECKED : 0u),
                IDM_TRAY_FAN_CURVE, L"Custom Fan Curve");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub_fan), L"Fan Mode");

    HMENU sub_rgb = CreatePopupMenu();
    for (int i = 0; i < 9; ++i) {
        RgbEffect eff = static_cast<RgbEffect>(i);
        UINT flags = MF_STRING | (st.anim_cfg.effect == eff ? MF_CHECKED : 0u);
        AppendMenuW(sub_rgb, flags, IDM_TRAY_RGB_ANIM_BASE + static_cast<UINT>(i), RgbEffectName(eff));
    }
    AppendMenuW(sub_rgb, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(sub_rgb, MF_STRING | (st.ui.backlight.enabled ? 0u : MF_CHECKED),
                IDM_TRAY_RGB_BL_OFF, st.ui.backlight.enabled ? L"Turn Backlight Off" : L"Turn Backlight On");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub_rgb), L"Keyboard Lighting");

    if (!st.ui.disp_info.supported_hz.empty()) {
        HMENU sub_hz = CreatePopupMenu();
        size_t cnt = std::min<size_t>(st.ui.disp_info.supported_hz.size(), 10);
        for (size_t i = 0; i < cnt; ++i) {
            uint32_t hz = st.ui.disp_info.supported_hz[i];
            std::wstring lbl = std::to_wstring(hz) + L" Hz";
            UINT flags = MF_STRING | (st.ui.disp_info.current_hz == hz ? MF_CHECKED : 0u);
            AppendMenuW(sub_hz, flags, IDM_TRAY_HZ_BASE + static_cast<UINT>(i), lbl.c_str());
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub_hz), L"Display Refresh Rate");
    }

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    if (!st.ui.bios_ready) {
        AppendMenuW(menu, MF_STRING, IDM_TRAY_ELEVATE, L"Restart as Administrator...");
    }
    AppendMenuW(menu, MF_STRING | (st.ui.autostart_enabled ? MF_CHECKED : 0u) | (IsProcessElevated() ? 0u : MF_GRAYED),
                IDM_TRAY_AUTOSTART, L"Start with Windows (Elevated)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_TRAY_QUIT, L"Quit BadOmen");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(st.hwnd);
    UINT cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                              pt.x, pt.y, 0, st.hwnd, nullptr);
    PostMessageW(st.hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);

    if (cmd == IDM_TRAY_OPEN) {
        ShowFromTray(st);
    } else if (cmd == IDM_TRAY_FNP_OSD) {
        TriggerFnPOsd(st);
    } else if (cmd == IDM_TRAY_HUD_TOGGLE) {
        ToggleVitalsHud(st, !st.cfg.vitals_hud_enabled);
    } else if (cmd >= IDM_TRAY_PERF_SLOT_BASE && cmd < IDM_TRAY_PERF_SLOT_BASE + 4) {
        DispatchProfile(st, slots[cmd - IDM_TRAY_PERF_SLOT_BASE].profile);
    } else if (cmd == IDM_TRAY_FAN_AUTO) {
        st.cfg.fan_curve_enabled = false;
        PersistConfig(st);
        EnqueueCmd(st, {HwCmdKind::SetFanAuto});
    } else if (cmd == IDM_TRAY_FAN_MAX) {
        st.cfg.fan_curve_enabled = false;
        PersistConfig(st);
        EnqueueCmd(st, {HwCmdKind::ToggleMaxFan});
    } else if (cmd == IDM_TRAY_FAN_CURVE) {
        DispatchFanCurveEnabled(st, !st.ui.fan_curve_active);
    } else if (cmd == IDM_TRAY_RGB_BL_OFF) {
        st.ui.backlight.enabled = !st.ui.backlight.enabled;
        PersistConfig(st);
        HwCmd c{};
        c.kind = HwCmdKind::SetBacklight;
        c.flag = st.ui.backlight.enabled;
        EnqueueCmd(st, std::move(c));
    } else if (cmd >= IDM_TRAY_RGB_ANIM_BASE && cmd < IDM_TRAY_RGB_ANIM_BASE + 9) {
        DispatchAnimation(st, static_cast<RgbEffect>(cmd - IDM_TRAY_RGB_ANIM_BASE));
    } else if (cmd >= IDM_TRAY_HZ_BASE && cmd < IDM_TRAY_HZ_BASE + 10) {
        size_t idx = cmd - IDM_TRAY_HZ_BASE;
        if (idx < st.ui.disp_info.supported_hz.size()) {
            ApplyDisplayHzAction(st, st.ui.disp_info.supported_hz[idx]);
        }
    } else if (cmd == IDM_TRAY_AUTOSTART) {
        wchar_t exe_path[MAX_PATH]{};
        if (GetModuleFileNameW(nullptr, exe_path, MAX_PATH) > 0) {
            HwCmd c{};
            c.kind = HwCmdKind::ToggleAutoStart;
            c.flag = !st.ui.autostart_enabled;
            c.text = exe_path;
            EnqueueCmd(st, std::move(c));
        }
    } else if (cmd == IDM_TRAY_ELEVATE) {
        RelaunchElevated(st);
    } else if (cmd == IDM_TRAY_QUIT) {
        QuitApp(st);
    }
}

// ============================================================================
// Rendering
// ============================================================================

void RenderSidebar(AppState& st, float H) {
    auto& c = st.canvas;
    const auto& u = st.ui;
    const float sw = 204.0f;
    c.FillRect(MakeRect(0.0f, 0.0f, sw, H),
               palette::Hex(palette::kBgSidebar, st.main_acrylic ? 0.45f : 1.0f));
    c.DrawLine(sw, 0.0f, sw, H, palette::Hex(palette::kBorder, st.main_acrylic ? 0.70f : 1.0f), 1.0f);

    c.DrawOmenDiamond(34.0f, 36.0f, 13.0f);
    c.DrawTextStr(L"BadOmen", MakeRect(56.0f, 16.0f, sw - 12.0f, 40.0f),
                  FontRole::Brand, palette::Hex(palette::kTextPrimary));
    c.DrawTextStr(L"HP OMEN & Victus", MakeRect(56.0f, 40.0f, sw - 12.0f, 54.0f),
                  FontRole::Small, palette::Hex(palette::kTextDim));

    const wchar_t* nav_labels[8] = {
        L"Dashboard", L"Performance", L"Lighting", L"Automation", L"Device", L"Displays", L"Settings", L"About"
    };
    const int nav_icons[8] = {0, 1, 2, 6, 3, 4, 5, 7};
    for (int i = 0; i < 8; ++i) {
        float y = 66.0f + i * 37.0f;
        int id = ID_NAV_DASHBOARD + i;
        c.DrawNavItem(id, MakeRect(12.0f, y, sw - 12.0f, y + 32.0f),
                      nav_labels[i], nav_icons[i], st.active_page == i, st.hovered_id == id);
    }

    float card_b = H - 70.0f;
    float card_t = card_b - 78.0f;
    UiRect sc = MakeRect(12.0f, card_t, sw - 12.0f, card_b);
    c.FillRoundRect(sc, 10.0f, palette::Hex(palette::kBgCard, st.main_acrylic ? 0.80f : 1.0f));
    c.StrokeRoundRect(sc, 10.0f, palette::Hex(palette::kBorder), 1.0f);

    if (u.bios_ready) {
        c.FillCircle(sc.left + 16.0f, sc.top + 18.0f, 4.0f, palette::Hex(palette::kGreen));
        c.DrawTextStr(L"BIOS Connected",
                      MakeRect(sc.left + 26.0f, sc.top + 10.0f, sc.right - 10.0f, sc.top + 26.0f),
                      FontRole::SmallBold, palette::Hex(palette::kTextPrimary));
        std::wstring line2 = L"Admin \u2022 Thermal ";
        line2 += (u.caps.design.thermal_policy_version == ThermalPolicyVersion::V1) ? L"V1" : L"V0";
        if (!u.sys_info.baseboard_product.empty()) line2 += L" \u2022 " + u.sys_info.baseboard_product;
        c.DrawTextStr(line2, MakeRect(sc.left + 12.0f, sc.top + 30.0f, sc.right - 10.0f, sc.top + 48.0f),
                      FontRole::Small, palette::Hex(palette::kTextMuted));
        std::wstring line3 = L"Resident Tray \u2022 " + FormatFloat1(u.working_set_mb) + L" MB";
        c.DrawTextStr(line3, MakeRect(sc.left + 12.0f, sc.top + 50.0f, sc.right - 10.0f, sc.top + 68.0f),
                      FontRole::Small, palette::Hex(palette::kTextDim));
    } else {
        c.FillCircle(sc.left + 16.0f, sc.top + 17.0f, 4.0f, palette::Hex(palette::kAmber));
        c.DrawTextStr(L"Limited (Non-Admin)",
                      MakeRect(sc.left + 26.0f, sc.top + 9.0f, sc.right - 10.0f, sc.top + 25.0f),
                      FontRole::SmallBold, palette::Hex(palette::kAmber));
        c.DrawButton(ID_BTN_ELEVATE,
                     MakeRect(sc.left + 10.0f, sc.top + 34.0f, sc.right - 10.0f, sc.bottom - 10.0f),
                     L"Elevate (Admin)", false, st.hovered_id == ID_BTN_ELEVATE, true, true);
    }

    float row_y = H - 58.0f;
    c.DrawButton(ID_BTN_HIDE_TRAY, MakeRect(12.0f, row_y, 134.0f, row_y + 32.0f),
                 L"Hide to Tray", false, st.hovered_id == ID_BTN_HIDE_TRAY);
    c.DrawButton(ID_BTN_REFRESH, MakeRect(140.0f, row_y, sw - 12.0f, row_y + 32.0f),
                 L"Sync", false, st.hovered_id == ID_BTN_REFRESH);

    c.DrawTextStr(st.cfg.close_to_tray ? L"Close [X] minimizes to tray" : L"Close [X] exits BadOmen",
                  MakeRect(8.0f, H - 22.0f, sw - 8.0f, H - 6.0f),
                  FontRole::Small, palette::Hex(palette::kTextDim), TextAlign::Center);
}

void RenderPageDashboard(AppState& st, float x0, float x1) {
    auto& c = st.canvas;
    const auto& u = st.ui;
    float cw = x1 - x0;

    UiRect c1 = MakeRect(x0, 62.0f, x1, 224.0f);
    c.DrawCard(c1, L"SYSTEM VITALS");
    c.DrawButton(ID_BTN_DASH_HUD,
                 MakeRect(x1 - 134.0f, c1.top + 8.0f, x1 - 14.0f, c1.top + 30.0f),
                 st.cfg.vitals_hud_enabled ? L"Vitals HUD: ON" : L"Vitals HUD",
                 st.cfg.vitals_hud_enabled, st.hovered_id == ID_BTN_DASH_HUD,
                 true, false, palette::Hex(palette::kCyan));

    float col_w = cw / 4.0f;
    float cy = 152.0f;
    float rad = 41.0f;

    double cpu_pct = std::max(0.0, u.tel.cpu_usage_pct);
    std::wstring cpu_sub;
    if (u.tel.cpu_temp_c > 0) {
        cpu_sub = std::to_wstring(u.tel.cpu_temp_c) + L"\u00B0C";
        if (u.tel.battery_pct >= 0) {
            cpu_sub += (u.tel.on_ac_power ? L" \u2022 AC " : L" \u2022 Bat ") +
                       std::to_wstring(u.tel.battery_pct) + L"%";
        }
    } else if (u.tel.battery_pct >= 0) {
        cpu_sub = std::wstring(u.tel.on_ac_power ? L"AC \u2022 " : L"Battery \u2022 ") +
                  std::to_wstring(u.tel.battery_pct) + L"%";
    } else {
        cpu_sub = L"AC Power";
    }
    c.DrawArcGauge(x0 + col_w * 0.5f, cy, rad, static_cast<float>(cpu_pct / 100.0),
                   u.tel.cpu_temp_c > 0 ? palette::FromRgb(TemperatureToColor(u.tel.cpu_temp_c))
                                        : palette::Hex(palette::kCyan),
                   std::to_wstring(static_cast<int>(std::round(cpu_pct))) + L"%",
                   L"CPU", cpu_sub);

    if (u.tel.nv.available && u.tel.nv.temp_c > 0) {
        float gp = std::clamp(static_cast<float>(u.tel.nv.temp_c - 25) / 70.0f, 0.05f, 1.0f);
        RgbColor tc = TemperatureToColor(u.tel.nv.temp_c);
        std::wstring gsub = FormatFloat1(std::max(0.0, u.tel.nv.power_watts)) + L" W \u2022 " +
                            std::to_wstring(std::max(0, u.tel.nv.gpu_util_pct)) + L"%";
        c.DrawArcGauge(x0 + col_w * 1.5f, cy, rad, gp, palette::FromRgb(tc),
                       std::to_wstring(u.tel.nv.temp_c) + L"\u00B0C", L"GPU", gsub);
    } else if (u.tel.nv.sleeping) {
        c.DrawArcGauge(x0 + col_w * 1.5f, cy, rad, 0.0f, palette::Hex(palette::kGreen),
                       L"D3", L"GPU", L"Sleeping (0 W)");
    } else if (u.bios_sensors.ir_temp_c > 0) {
        float gp = std::clamp(static_cast<float>(u.bios_sensors.ir_temp_c - 25) / 65.0f, 0.05f, 1.0f);
        RgbColor tc = TemperatureToColor(u.bios_sensors.ir_temp_c);
        c.DrawArcGauge(x0 + col_w * 1.5f, cy, rad, gp, palette::FromRgb(tc),
                       std::to_wstring(u.bios_sensors.ir_temp_c) + L"\u00B0C", L"CHASSIS", L"BIOS IR Sensor");
    } else {
        c.DrawArcGauge(x0 + col_w * 1.5f, cy, rad, 0.0f, palette::Hex(palette::kTextDim),
                       L"-", L"GPU", L"dGPU Inactive");
    }

    std::wstring ram_sub = FormatFloat1(static_cast<double>(u.tel.ram_used_mb) / 1024.0) + L" / " +
                           FormatFloat1(static_cast<double>(u.tel.ram_total_mb) / 1024.0) + L" GB";
    c.DrawArcGauge(x0 + col_w * 2.5f, cy, rad, static_cast<float>(u.tel.ram_load_pct) / 100.0f,
                   palette::Hex(0xA855F7),
                   std::to_wstring(u.tel.ram_load_pct) + L"%",
                   L"MEMORY", ram_sub);

    uint32_t max_rpm = 0;
    for (uint32_t r : u.fan_rpms) max_rpm = std::max(max_rpm, r);
    if (!u.fan_rpms.empty()) {
        std::wstring fsub;
        for (size_t i = 0; i < u.fan_rpms.size() && i < 2; ++i) {
            if (i > 0) fsub += L" \u2022 ";
            fsub += L"F" + std::to_wstring(i + 1) + L" " + std::to_wstring(u.fan_rpms[i]);
        }
        UiColor fcol = u.max_fan_on ? palette::Hex(palette::kAccent)
                                    : (max_rpm > 4000 ? palette::Hex(palette::kAmber)
                                                      : palette::Hex(palette::kGreen));
        c.DrawArcGauge(x0 + col_w * 3.5f, cy, rad, std::clamp(static_cast<float>(max_rpm) / 5800.0f, 0.0f, 1.0f),
                       fcol, std::to_wstring(max_rpm), L"FAN RPM", fsub);
    } else {
        c.DrawArcGauge(x0 + col_w * 3.5f, cy, rad, 0.0f, palette::Hex(palette::kTextDim),
                       L"-", L"FAN RPM", u.bios_ready ? L"Idle / 0 RPM" : L"Admin required");
    }

    UiRect c2 = MakeRect(x0, 236.0f, x1, 336.0f);
    c.DrawCard(c2, L"PERFORMANCE PROFILE  (Fn+P)");
    std::wstring fan_badge = u.max_fan_on ? L"Fans: Max Turbo"
                                          : (u.fan_curve_active
                                                 ? (L"Fans: Curve " + std::to_wstring(u.fan_curve_target_pct) + L"%")
                                                 : (u.manual_fan_active
                                                        ? (L"Fans: Manual " + std::to_wstring(u.manual_fan_pct) + L"%")
                                                        : (u.profile_fan_active
                                                               ? (u.fan_idle_mode
                                                                      ? (L"Fans: Auto (" + std::wstring(ThermalProfileName(u.effective_profile)) + L" Idle)")
                                                                      : (L"Fans: Auto (" + std::wstring(ThermalProfileName(u.effective_profile)) +
                                                                         L" " + std::to_wstring(u.fan_target_rpm) + L" RPM)"))
                                                               : L"Fans: BIOS Auto")));
    if (u.auto_game_boost_active && !u.auto_active_game.empty()) {
        fan_badge = L"Game Boost (" + u.auto_active_game + L")  \u2022  " + fan_badge;
    } else if (u.auto_battery_eco_active) {
        fan_badge = L"Auto-Eco  \u2022  " + fan_badge;
    }
    c.DrawTextStr(fan_badge, MakeRect(x0 + 220.0f, c2.top + 10.0f, x1 - 16.0f, c2.top + 28.0f),
                  FontRole::SmallBold,
                  palette::Hex((u.max_fan_on || u.auto_game_boost_active) ? palette::kAmber
                                                                          : (u.fan_curve_active ? palette::kCyan : palette::kTextMuted)),
                  TextAlign::Trailing);

    auto slots = GetProfileSlots(u);
    float gap = 10.0f;
    float pw = (cw - 32.0f - gap * 3.0f) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        int id = ID_PERF_SLOT_BASE + i;
        float px = x0 + 16.0f + i * (pw + gap);
        c.DrawModeCard(id, MakeRect(px, c2.top + 36.0f, px + pw, c2.bottom - 12.0f),
                       slots[i].name, slots[i].sub,
                       st.cfg.thermal_profile == slots[i].profile,
                       st.hovered_id == id, u.bios_ready,
                       palette::Hex(slots[i].accent_hex));
    }

    UiRect c3 = MakeRect(x0, 348.0f, x1, 434.0f);
    c.DrawCard(c3, L"DISPLAY REFRESH RATE");
    if (u.disp_info.width > 0) {
        std::wstring dstr = std::to_wstring(u.disp_info.width) + L" \u00D7 " +
                            std::to_wstring(u.disp_info.height) + L" @ " +
                            std::to_wstring(u.disp_info.current_hz) + L" Hz";
        c.DrawTextStr(dstr, MakeRect(x1 - 240.0f, c3.top + 10.0f, x1 - 16.0f, c3.top + 28.0f),
                      FontRole::SmallBold, palette::Hex(palette::kCyan), TextAlign::Trailing);
    }
    size_t hz_n = std::min<size_t>(u.disp_info.supported_hz.size(), 8);
    if (hz_n > 0) {
        float hgap = 8.0f;
        float hw_btn = std::min(110.0f, (cw - 32.0f - hgap * (static_cast<float>(hz_n) - 1.0f)) / static_cast<float>(hz_n));
        for (size_t i = 0; i < hz_n; ++i) {
            uint32_t hz = u.disp_info.supported_hz[i];
            int id = ID_HZ_BASE + static_cast<int>(i);
            float bx = x0 + 16.0f + static_cast<float>(i) * (hw_btn + hgap);
            c.DrawButton(id, MakeRect(bx, c3.top + 38.0f, bx + hw_btn, c3.bottom - 12.0f),
                         std::to_wstring(hz) + L" Hz",
                         u.disp_info.current_hz == hz, st.hovered_id == id, true, false,
                         palette::Hex(palette::kCyan));
        }
    } else {
        c.DrawTextStr(L"Detecting display modes...",
                      MakeRect(x0 + 16.0f, c3.top + 38.0f, x1 - 16.0f, c3.bottom - 12.0f),
                      FontRole::Small, palette::Hex(palette::kTextDim));
    }

    UiRect c4 = MakeRect(x0, 446.0f, x1, 566.0f);
    c.DrawCard(c4, L"KEYBOARD LIGHTING");

    c.DrawTextStr(u.backlight.enabled ? L"Backlight ON" : L"Backlight OFF",
                  MakeRect(x1 - 168.0f, c4.top + 10.0f, x1 - 66.0f, c4.top + 28.0f),
                  FontRole::SmallBold,
                  palette::Hex(u.backlight.enabled ? palette::kTextPrimary : palette::kTextDim),
                  TextAlign::Trailing);
    c.DrawToggle(ID_TOGGLE_BACKLIGHT,
                 MakeRect(x1 - 58.0f, c4.top + 10.0f, x1 - 16.0f, c4.top + 30.0f),
                 u.backlight.enabled, st.hovered_id == ID_TOGGLE_BACKLIGHT, true);

    float bar_x0 = x0 + 16.0f;
    float bar_x1 = x0 + cw * 0.56f;
    const int order[4] = {2, 3, 1, 0};
    const wchar_t* znames[4] = {L"Left", L"WASD", L"Center", L"Right"};
    float zw = (bar_x1 - bar_x0 - 18.0f) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        int z = (u.caps.wmi_rgb_zone_count == 1) ? 0 : order[i];
        RgbColor col = u.backlight.enabled ? st.displayed_colors.zones[z] : RgbColor{30, 34, 46};
        float zx = bar_x0 + i * (zw + 6.0f);
        UiRect zr = MakeRect(zx, c4.top + 42.0f, zx + zw, c4.bottom - 14.0f);
        c.FillRoundRect(zr, 8.0f, palette::FromRgb(col, u.backlight.enabled ? 0.25f : 1.0f));
        c.StrokeRoundRect(zr, 8.0f, palette::FromRgb(col, u.backlight.enabled ? 0.90f : 0.4f), 1.4f);
        c.FillCircle((zr.left + zr.right) * 0.5f, zr.top + 20.0f, 7.0f, palette::FromRgb(col));
        c.DrawTextStr(znames[i], MakeRect(zr.left, zr.top + 36.0f, zr.right, zr.bottom - 4.0f),
                      FontRole::SmallBold, palette::Hex(palette::kTextPrimary), TextAlign::Center);
    }

    float qx0 = bar_x1 + 14.0f;
    float qw = (x1 - 16.0f - qx0 - 8.0f) / 2.0f;
    const struct { int id; const wchar_t* lbl; bool act; } qbtns[4] = {
        {ID_ANIM_BASE + static_cast<int>(RgbEffect::Static), L"Static", st.anim_cfg.effect == RgbEffect::Static},
        {ID_ANIM_BASE + static_cast<int>(RgbEffect::RainbowWave), L"Rainbow", st.anim_cfg.effect == RgbEffect::RainbowWave},
        {ID_ANIM_BASE + static_cast<int>(RgbEffect::ThermalVitals), L"Thermal Vitals", st.anim_cfg.effect == RgbEffect::ThermalVitals},
        {ID_DASH_LIGHTING_CUSTOM, L"Customize \u203A", false},
    };
    for (int i = 0; i < 4; ++i) {
        int r = i / 2;
        int col = i % 2;
        float bx = qx0 + col * (qw + 8.0f);
        float by = c4.top + 42.0f + r * 34.0f;
        c.DrawButton(qbtns[i].id, MakeRect(bx, by, bx + qw, by + 28.0f),
                     qbtns[i].lbl, qbtns[i].act, st.hovered_id == qbtns[i].id);
    }
}

void RenderPagePerformance(AppState& st, float x0, float x1) {
    auto& c = st.canvas;
    const auto& u = st.ui;
    float cw = x1 - x0;

    UiRect c1 = MakeRect(x0, 62.0f, x1, 182.0f);
    c.DrawCard(c1, L"THERMAL & PERFORMANCE PROFILE");

    c.DrawTextStr(L"Sync Windows Power Mode",
                  MakeRect(x1 - 240.0f, c1.top + 10.0f, x1 - 66.0f, c1.top + 28.0f),
                  FontRole::Small, palette::Hex(palette::kTextMuted), TextAlign::Trailing);
    c.DrawToggle(ID_TOGGLE_SYNC_POWER,
                 MakeRect(x1 - 58.0f, c1.top + 10.0f, x1 - 16.0f, c1.top + 30.0f),
                 st.cfg.sync_win_power, st.hovered_id == ID_TOGGLE_SYNC_POWER, true);

    auto slots = GetProfileSlots(u);
    float gap = 10.0f;
    float pw = (cw - 32.0f - gap * 3.0f) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        int id = ID_PERF_SLOT_BASE + i;
        float px = x0 + 16.0f + i * (pw + gap);
        c.DrawModeCard(id, MakeRect(px, c1.top + 34.0f, px + pw, c1.top + 88.0f),
                       slots[i].name, slots[i].sub,
                       st.cfg.thermal_profile == slots[i].profile,
                       st.hovered_id == id, u.bios_ready,
                       palette::Hex(slots[i].accent_hex));
    }

    std::wstring pfoot = L"Windows Power: " + std::wstring(WinPowerOverlayName(u.win_power)) +
                         L"   \u2022   Fn+P opens quick switcher overlay";
    if (u.bios_ready) {
        pfoot += L"   \u2022   BIOS ";
        pfoot += ThermalPolicyVersionName(u.caps.design.thermal_policy_version);
    }
    c.DrawTextStr(pfoot, MakeRect(x0 + 16.0f, c1.top + 94.0f, x1 - 150.0f, c1.bottom - 5.0f),
                  FontRole::Small, palette::Hex(palette::kTextDim));
    c.DrawButton(ID_BTN_PREVIEW_OSD,
                 MakeRect(x1 - 144.0f, c1.top + 93.0f, x1 - 16.0f, c1.bottom - 6.0f),
                 L"Test Fn+P OSD", false, st.hovered_id == ID_BTN_PREVIEW_OSD, true, false,
                 palette::Hex(palette::kCyan));

    UiRect c2 = MakeRect(x0, 190.0f, x1, 398.0f);
    c.DrawCard(c2, L"FAN CONTROL & CUSTOM CURVE");

    std::wstring rpm_hdr;
    if (!u.fan_rpms.empty()) {
        for (size_t i = 0; i < u.fan_rpms.size(); ++i) {
            if (i > 0) rpm_hdr += L"   \u2022   ";
            rpm_hdr += L"Fan " + std::to_wstring(i + 1) + L": " + std::to_wstring(u.fan_rpms[i]) + L" RPM";
        }
    } else {
        rpm_hdr = u.bios_ready ? L"Live RPM unavailable" : L"Elevate for live fan control";
    }
    c.DrawTextStr(rpm_hdr, MakeRect(x0 + 210.0f, c2.top + 10.0f, x1 - 16.0f, c2.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(palette::kCyan), TextAlign::Trailing);

    bool can_table = u.bios_ready && u.caps.fan_table.valid();
    c.DrawButton(ID_FAN_AUTO, MakeRect(x0 + 16.0f, c2.top + 32.0f, x0 + 114.0f, c2.top + 60.0f),
                 L"Auto", !u.max_fan_on && !u.manual_fan_active && !u.fan_curve_active,
                 st.hovered_id == ID_FAN_AUTO, u.bios_ready);
    c.DrawButton(ID_FAN_MAX, MakeRect(x0 + 122.0f, c2.top + 32.0f, x0 + 234.0f, c2.top + 60.0f),
                 L"Max Fan", u.max_fan_on,
                 st.hovered_id == ID_FAN_MAX, u.bios_ready && u.caps.max_fan_supported,
                 false, palette::Hex(palette::kAmber));
    c.DrawButton(ID_FAN_CURVE, MakeRect(x0 + 242.0f, c2.top + 32.0f, x0 + 368.0f, c2.top + 60.0f),
                 L"Custom Curve", u.fan_curve_active,
                 st.hovered_id == ID_FAN_CURVE, can_table,
                 false, palette::Hex(palette::kAccent));

    std::wstring fmeta;
    uint32_t fmeta_col = palette::kTextMuted;
    if (u.fan_curve_active) {
        fmeta = L"Custom (" + std::to_wstring(u.fan_curve_temp_c) + L"\u00B0C smooth -> " +
                std::to_wstring(u.fan_curve_target_pct) + L"%)";
        fmeta_col = u.fan_curve_has_cpu ? palette::kAccentGlow : palette::kAmber;
    } else if (u.profile_fan_active) {
        if (u.fan_idle_mode) {
            fmeta = std::wstring(ThermalProfileName(u.effective_profile)) + L" Auto (Idle 0 RPM)";
        } else {
            fmeta = std::wstring(ThermalProfileName(u.effective_profile)) + L" Auto (" +
                    std::to_wstring(u.fan_target_rpm) + L" RPM";
            if (!u.fan_driver_sensor.empty()) {
                fmeta += L" \u2022 " + u.fan_driver_sensor;
            }
            fmeta += L")";
        }
        fmeta_col = palette::kCyan;
    } else if (!u.fan_curve_source.empty()) {
        fmeta = u.fan_curve_has_cpu
                    ? (L"Source: " + u.fan_curve_source + L" (CPU/GPU/BIOS)")
                    : (L"GPU/Chassis only: " + u.fan_curve_source + L" (no CPU sensor)");
        fmeta_col = u.fan_curve_has_cpu ? palette::kTextMuted : palette::kAmber;
    } else if (u.caps.fan_table.valid()) {
        fmeta = L"BIOS Table: " +
                std::to_wstring(static_cast<unsigned>(u.caps.fan_table.MinFan0Level()) * 100u) +
                L" - " +
                std::to_wstring(static_cast<unsigned>(u.caps.fan_table.MaxFan0Level()) * 100u) + L" RPM";
    } else {
        fmeta = L"Drag 5 points to customize curve";
    }
    c.DrawTextStr(fmeta, MakeRect(x0 + 374.0f, c2.top + 32.0f, x1 - 16.0f, c2.top + 60.0f),
                  FontRole::Small, palette::Hex(fmeta_col), TextAlign::Trailing);

    // Left 60%: interactive 5-point custom fan curve graph
    float graph_w = std::max(340.0f, (cw - 44.0f) * 0.60f);
    UiRect graph_r = MakeRect(x0 + 16.0f, c2.top + 68.0f, x0 + 16.0f + graph_w, c2.bottom - 10.0f);
    int live_t = (u.fan_curve_active || u.profile_fan_active) ? u.fan_curve_temp_c : u.last_temp_c;
    int live_pct = u.fan_curve_active ? static_cast<int>(u.fan_curve_target_pct) : -1;
    int drag_pt_id = (st.dragging_curve_idx >= 0) ? (ID_CURVE_PT_BASE + st.dragging_curve_idx) : ID_NONE;
    st.curve_plot_rect = c.DrawFanCurveEditor(
        graph_r, st.cfg.fan_curve_points, live_t, live_pct,
        u.fan_curve_active, true, ID_CURVE_PT_BASE, st.hovered_id, drag_pt_id);

    // Right 40%: Curve Presets + Fixed Manual Fan Override slider + thermal safety note
    float rx0 = graph_r.right + 12.0f;
    float rw = x1 - 16.0f - rx0;
    FanCurvePreset active_preset = DetectFanCurvePreset(st.cfg.fan_curve_points);

    c.DrawTextStr(L"CURVE PRESETS",
                  MakeRect(rx0, c2.top + 66.0f, rx0 + 130.0f, c2.top + 82.0f),
                  FontRole::Section, palette::Hex(palette::kTextDim));
    c.DrawTextStr(FanCurvePresetName(active_preset),
                  MakeRect(rx0 + 130.0f, c2.top + 66.0f, x1 - 16.0f, c2.top + 82.0f),
                  FontRole::SmallBold, palette::Hex(palette::kCyan), TextAlign::Trailing);

    const wchar_t* cp_names[3] = {L"Quiet", L"Balanced", L"Aggressive"};
    float cp_w = (rw - 12.0f) / 3.0f;
    for (int i = 0; i < 3; ++i) {
        int id = ID_CURVE_PRESET_BASE + i;
        float bx = rx0 + i * (cp_w + 6.0f);
        c.DrawButton(id, MakeRect(bx, c2.top + 86.0f, bx + cp_w, c2.top + 112.0f),
                     cp_names[i], static_cast<int>(active_preset) == i,
                     st.hovered_id == id, true, false, palette::Hex(palette::kCyan));
    }

    c.DrawTextStr(L"Fixed Manual",
                  MakeRect(rx0, c2.top + 120.0f, rx0 + 100.0f, c2.top + 138.0f),
                  FontRole::SmallBold,
                  palette::Hex(can_table ? palette::kTextPrimary : palette::kTextDim));
    std::wstring target_str = L"Inactive";
    if (can_table) {
        auto lvls = FanLevelsForPercent(u.caps.fan_table, u.manual_fan_pct);
        if (!lvls.empty()) {
            target_str = std::to_wstring(u.manual_fan_pct) + L"% (" +
                         std::to_wstring(static_cast<unsigned>(lvls[0]) * 100u) + L" RPM)";
        }
    }
    c.DrawTextStr(target_str, MakeRect(rx0 + 96.0f, c2.top + 120.0f, x1 - 16.0f, c2.top + 138.0f),
                  FontRole::SmallBold,
                  palette::Hex(u.manual_fan_active ? palette::kAccentGlow : palette::kTextMuted),
                  TextAlign::Trailing);

    c.DrawSlider(ID_SLIDER_FAN, MakeRect(rx0, c2.top + 138.0f, x1 - 16.0f, c2.top + 164.0f),
                 static_cast<float>(u.manual_fan_pct) / 100.0f,
                 st.hovered_id == ID_SLIDER_FAN, st.dragging_slider_id == ID_SLIDER_FAN,
                 can_table, palette::Hex(palette::kAccent));

    c.DrawTextStr(L"Safety floor: \u226586\u00B0C min 75% \u2022 \u226592\u00B0C 100%",
                  MakeRect(rx0, c2.top + 170.0f, x1 - 16.0f, c2.bottom - 8.0f),
                  FontRole::Small, palette::Hex(palette::kTextDim));

    UiRect c3 = MakeRect(x0, 406.0f, x1, 498.0f);
    c.DrawCard(c3, L"GPU POWER BUDGET (cTGP & DYNAMIC BOOST)");
    bool can_gp = u.bios_ready && u.caps.gpu_power_supported;
    float gw = (cw - 32.0f - 20.0f) / 3.0f;
    const struct { int id; const wchar_t* title; const wchar_t* sub; bool active; } gcards[3] = {
        {ID_GPUPWR_MIN, L"Base TGP", L"Base TGP \u2022 quietest GPU", !u.gpu_power.ctgp && !u.gpu_power.ppab},
        {ID_GPUPWR_MED, L"Medium (cTGP)", L"Custom TGP power limit", u.gpu_power.ctgp && !u.gpu_power.ppab},
        {ID_GPUPWR_MAX, L"Maximum (+PPAB)", L"cTGP + NVIDIA Dynamic Boost", u.gpu_power.ctgp && u.gpu_power.ppab},
    };
    for (int i = 0; i < 3; ++i) {
        float gx = x0 + 16.0f + i * (gw + 10.0f);
        c.DrawModeCard(gcards[i].id, MakeRect(gx, c3.top + 32.0f, gx + gw, c3.bottom - 8.0f),
                       gcards[i].title, gcards[i].sub, can_gp && gcards[i].active,
                       st.hovered_id == gcards[i].id, can_gp);
    }

    UiRect c4 = MakeRect(x0, 506.0f, x1, 582.0f);
    c.DrawCard(c4, L"BIOS SENSORS & POWER DIAGNOSTICS");
    if (u.bios_ready) {
        std::wstring srow;
        auto add_t = [&](const wchar_t* lbl, int v) {
            if (v >= 0) {
                if (!srow.empty()) srow += L"    ";
                srow += std::wstring(lbl) + L": " + std::to_wstring(v) + L"\u00B0C";
            }
        };
        add_t(L"IR Skin", u.bios_sensors.ir_temp_c);
        add_t(L"PCH", u.bios_sensors.pch_temp_c);
        add_t(L"VRM", u.bios_sensors.vrm_temp_c);
        add_t(L"Ambient", u.bios_sensors.ambient_temp_c);
        add_t(L"NB Amb", u.bios_sensors.nb_ambient_temp_c);
        if (srow.empty()) srow = L"No active BIOS board sensors reported.";

        std::wstring prow;
        if (u.power_diag.has_adapter) {
            prow += L"AC Adapter: " + std::to_wstring(u.power_diag.adapter_watts) + L"W";
            if (u.power_diag.low_wattage_adapter) {
                prow += L" (Low-Wattage)";
            }
        } else if (u.caps.design.valid && u.caps.design.shipping_adapter_watts > 0) {
            prow += L"PSU Design: " + std::to_wstring(u.caps.design.shipping_adapter_watts) + L"W";
        }
        if (u.power_diag.has_power_data && u.power_diag.pl4_watts > 0) {
            if (!prow.empty()) prow += L"   \u2022   ";
            prow += L"PL4: " + std::to_wstring(u.power_diag.pl4_watts) + L"W";
        }
        if (u.power_diag.has_protection) {
            if (!prow.empty()) prow += L"   \u2022   ";
            prow += std::wstring(L"OCP: ") + (u.power_diag.ocp_active ? L"TRIP" : L"OK") +
                    L"  OTP: " + (u.power_diag.otp_active ? L"TRIP" : L"OK");
        }
        if (u.power_diag.has_throttling) {
            if (!prow.empty()) prow += L"   \u2022   ";
            prow += std::wstring(L"Thermal Throttle: ") + (u.power_diag.thermal_throttling ? L"YES" : L"No");
        }
        if (u.gov_active && u.gov_clip_reason != PowerClipReason::None) {
            if (!prow.empty()) prow += L"   \u2022   ";
            prow += std::wstring(L"Governor: ") + PowerClipReasonName(u.gov_clip_reason) +
                    L" (" + std::to_wstring(u.gov_active_pl1) + L"W)";
        }
        if (prow.empty()) prow = L"Power diagnostics ready.";

        c.DrawTextStr(srow, MakeRect(x0 + 16.0f, c4.top + 30.0f, x1 - 16.0f, c4.top + 50.0f),
                      FontRole::Mono, palette::Hex(palette::kTextPrimary));
        c.DrawTextStr(prow, MakeRect(x0 + 16.0f, c4.top + 50.0f, x1 - 16.0f, c4.bottom - 6.0f),
                      FontRole::Small, palette::Hex(palette::kTextMuted));
    } else {
        c.DrawTextStr(L"Run as Administrator to read live BIOS thermal sensors, AC adapter wattage, and OCP/OTP flags.",
                      MakeRect(x0 + 16.0f, c4.top + 34.0f, x1 - 16.0f, c4.bottom - 8.0f),
                      FontRole::Small, palette::Hex(palette::kTextDim));
    }
}

void RenderPageAutomation(AppState& st, float x0, float x1) {
    auto& c = st.canvas;
    const auto& u = st.ui;
    const auto& ac = st.cfg.automation;

    // Card 1: Battery & AC Power Automation
    UiRect c1 = MakeRect(x0, 62.0f, x1, 196.0f);
    c.DrawCard(c1, L"BATTERY & AC POWER AUTOMATION");

    std::wstring pwr_badge = u.tel.on_ac_power ? L"AC Power" : L"Battery Power";
    if (u.disp_info.current_hz > 0) pwr_badge += L" \u2022 " + std::to_wstring(u.disp_info.current_hz) + L" Hz";
    if (u.auto_battery_eco_active) pwr_badge += L" \u2022 Auto-Eco";
    c.DrawTextStr(pwr_badge, MakeRect(x0 + 260.0f, c1.top + 10.0f, x1 - 16.0f, c1.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(u.tel.on_ac_power ? palette::kCyan : palette::kGreen),
                  TextAlign::Trailing);

    uint32_t dc_hz = ResolveBatteryRefreshHz(u.disp_info.supported_hz, ac.battery_refresh_hz);
    uint32_t ac_hz = ResolveAcRefreshHz(u.disp_info.supported_hz, ac.ac_refresh_hz, 0);
    std::wstring hz_desc = L"Automatically drops refresh rate on battery and restores max Hz on AC";
    if (dc_hz > 0 && ac_hz > 0) {
        hz_desc = L"Switches to " + std::to_wstring(dc_hz) + L" Hz on battery and restores " +
                  std::to_wstring(ac_hz) + L" Hz on AC";
    }

    auto draw_row = [&](float ry, int toggle_id, const wchar_t* title, const std::wstring& desc,
                        bool checked, bool enabled, bool divider) {
        c.DrawTextStr(title, MakeRect(x0 + 16.0f, ry, x1 - 76.0f, ry + 18.0f),
                      FontRole::BodyBold,
                      palette::Hex(enabled ? palette::kTextPrimary : palette::kTextMuted));
        c.DrawTextStr(desc, MakeRect(x0 + 16.0f, ry + 18.0f, x1 - 76.0f, ry + 35.0f),
                      FontRole::Small, palette::Hex(palette::kTextMuted));
        c.DrawToggle(toggle_id, MakeRect(x1 - 58.0f, ry + 6.0f, x1 - 16.0f, ry + 28.0f),
                     checked, st.hovered_id == toggle_id, enabled);
        if (divider) {
            c.DrawLine(x0 + 16.0f, ry + 42.0f, x1 - 16.0f, ry + 42.0f, palette::Hex(palette::kBorder, 0.7f), 1.0f);
        }
    };

    draw_row(c1.top + 34.0f, ID_TOGGLE_AUTO_HZ,
             L"Auto-switch Display Refresh Rate on Battery / AC",
             hz_desc, ac.auto_hz_on_battery, true, true);

    draw_row(c1.top + 84.0f, ID_TOGGLE_AUTO_ECO,
             L"Auto-switch to Eco Profile on Battery",
             u.bios_ready
                 ? L"Enables Eco + efficiency power mode on battery and restores your previous AC profile"
                 : L"Requires Admin \u2022 Click Elevate to switch BIOS thermal profiles automatically",
             ac.auto_eco_on_battery, u.bios_ready, false);

    // Card 2: Game Auto-Boost
    UiRect c2 = MakeRect(x0, 208.0f, x1, 410.0f);
    c.DrawCard(c2, L"GAME AUTO-BOOST");

    auto watch_list = ParseExeWatchList(ac.game_boost_exes);
    std::wstring gb_badge = u.auto_game_boost_active
                                ? (L"Boosting: " + u.auto_active_game)
                                : (ac.game_boost_enabled
                                       ? (L"Watching " + std::to_wstring(watch_list.size()) + L" games (AC only)")
                                       : L"Disabled");
    c.DrawTextStr(gb_badge, MakeRect(x0 + 340.0f, c2.top + 10.0f, x1 - 16.0f, c2.top + 28.0f),
                  FontRole::SmallBold,
                  palette::Hex(u.auto_game_boost_active ? palette::kGreen
                                                        : (ac.game_boost_enabled ? palette::kCyan : palette::kTextDim)),
                  TextAlign::Trailing);

    draw_row(c2.top + 34.0f, ID_TOGGLE_GAME_BOOST,
             L"Auto-boost Thermal Profile When Game Launches",
             L"Switches profile while a listed game runs on AC and restores on exit",
             ac.game_boost_enabled, u.bios_ready, true);

    c.DrawTextStr(L"Boost Target Profile",
                  MakeRect(x0 + 16.0f, c2.top + 86.0f, x0 + 180.0f, c2.top + 114.0f),
                  FontRole::SmallBold, palette::Hex(palette::kTextMuted));
    c.DrawButton(ID_BOOST_PERF, MakeRect(x0 + 184.0f, c2.top + 86.0f, x0 + 314.0f, c2.top + 114.0f),
                 L"Performance", ac.game_boost_profile == ThermalProfile::Performance,
                 st.hovered_id == ID_BOOST_PERF, u.bios_ready, false, palette::Hex(palette::kAmber));
    bool can_unl = u.bios_ready && u.caps.design.extreme_mode_supported;
    c.DrawButton(ID_BOOST_UNLEASHED, MakeRect(x0 + 322.0f, c2.top + 86.0f, x0 + 452.0f, c2.top + 114.0f),
                 L"Unleashed", ac.game_boost_profile == ThermalProfile::Unleashed,
                 st.hovered_id == ID_BOOST_UNLEASHED, can_unl, false, palette::Hex(palette::kAccent));

    // Watched executables list & Add / Reset buttons
    UiRect list_r = MakeRect(x0 + 16.0f, c2.top + 124.0f, x1 - 226.0f, c2.bottom - 12.0f);
    c.FillRoundRect(list_r, 8.0f, palette::Hex(palette::kBgControl));
    c.StrokeRoundRect(list_r, 8.0f, palette::Hex(palette::kBorder), 1.0f);
    c.DrawTextStr(L"WATCHED EXECUTABLES (" + std::to_wstring(watch_list.size()) + L") \u2022 EDITABLE IN CONFIG.INI",
                  MakeRect(list_r.left + 10.0f, list_r.top + 6.0f, list_r.right - 10.0f, list_r.top + 22.0f),
                  FontRole::Section, palette::Hex(palette::kTextDim));
    c.DrawTextStr(ac.game_boost_exes.empty() ? L"(None configured)" : ac.game_boost_exes,
                  MakeRect(list_r.left + 10.0f, list_r.top + 24.0f, list_r.right - 10.0f, list_r.bottom - 6.0f),
                  FontRole::Mono, palette::Hex(palette::kTextPrimary));

    c.DrawButton(ID_BTN_ADD_GAME_EXE,
                 MakeRect(x1 - 216.0f, c2.top + 124.0f, x1 - 96.0f, c2.top + 156.0f),
                 L"Add Game...", false, st.hovered_id == ID_BTN_ADD_GAME_EXE, true, false,
                 palette::Hex(palette::kCyan));
    c.DrawButton(ID_BTN_RESET_GAME_EXES,
                 MakeRect(x1 - 88.0f, c2.top + 124.0f, x1 - 16.0f, c2.top + 156.0f),
                 L"Reset", false, st.hovered_id == ID_BTN_RESET_GAME_EXES);
    c.DrawTextStr(L"Paused on battery",
                  MakeRect(x1 - 216.0f, c2.top + 162.0f, x1 - 16.0f, c2.bottom - 10.0f),
                  FontRole::Small, palette::Hex(palette::kTextDim), TextAlign::Center);

    // Card 3: Floating Always-on-Top Vitals HUD
    UiRect c3 = MakeRect(x0, 422.0f, x1, 574.0f);
    c.DrawCard(c3, L"FLOATING ALWAYS-ON-TOP VITALS HUD");

    const wchar_t* corner_names[4] = {L"Top-Left", L"Top-Right", L"Bottom-Left", L"Bottom-Right"};
    std::wstring hud_badge = st.cfg.vitals_hud_enabled
                                 ? (L"Visible (" + std::wstring(corner_names[std::clamp<uint8_t>(st.cfg.vitals_hud_corner, 0, 3)]) + L")")
                                 : L"Hidden";
    c.DrawTextStr(hud_badge, MakeRect(x0 + 280.0f, c3.top + 10.0f, x1 - 16.0f, c3.top + 28.0f),
                  FontRole::SmallBold,
                  palette::Hex(st.cfg.vitals_hud_enabled ? palette::kGreen : palette::kTextDim),
                  TextAlign::Trailing);

    draw_row(c3.top + 34.0f, ID_TOGGLE_VITALS_HUD,
             L"Show Compact Click-Through Vitals Overlay",
             L"Compact overlay showing CPU, GPU, RAM, Fan RPM, and active profile",
             st.cfg.vitals_hud_enabled, true, true);

    c.DrawTextStr(L"Screen Corner",
                  MakeRect(x0 + 16.0f, c3.top + 92.0f, x0 + 132.0f, c3.bottom - 14.0f),
                  FontRole::SmallBold, palette::Hex(palette::kTextMuted));
    float cx0 = x0 + 138.0f;
    float cbtn_w = (x1 - 16.0f - cx0 - 24.0f) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        int id = ID_HUD_CORNER_BASE + i;
        float bx = cx0 + i * (cbtn_w + 8.0f);
        c.DrawButton(id, MakeRect(bx, c3.top + 96.0f, bx + cbtn_w, c3.bottom - 16.0f),
                     corner_names[i], st.cfg.vitals_hud_corner == static_cast<uint8_t>(i),
                     st.hovered_id == id, true, false, palette::Hex(palette::kCyan));
    }
}

void RenderPageLighting(AppState& st, float x0, float x1) {
    auto& c = st.canvas;
    const auto& u = st.ui;
    float cw = x1 - x0;

    UiRect c1 = MakeRect(x0, 62.0f, x1, 252.0f);
    c.DrawCard(c1, L"INTERACTIVE KEYBOARD PREVIEW");

    std::wstring kb_badge;
    if (u.bios_ready) kb_badge = KeyboardLightingTypeName(u.caps.kb_type);
    else if (u.has_hid_lamp) kb_badge = L"USB HID LampArray";
    else kb_badge = L"Preview Mode";

    c.DrawTextStr(kb_badge,
                  MakeRect(x0 + 215.0f, c1.top + 10.0f, x1 - 246.0f, c1.top + 28.0f),
                  FontRole::Small, palette::Hex(palette::kTextDim), TextAlign::Trailing);
    c.DrawTextStr(L"Idle Off",
                  MakeRect(x1 - 242.0f, c1.top + 10.0f, x1 - 178.0f, c1.top + 28.0f),
                  FontRole::Small, palette::Hex(u.bios_ready ? palette::kTextMuted : palette::kTextDim),
                  TextAlign::Trailing);
    c.DrawToggle(ID_TOGGLE_IDLE_BL,
                 MakeRect(x1 - 172.0f, c1.top + 10.0f, x1 - 130.0f, c1.top + 30.0f),
                 st.cfg.backlight_idle_off, st.hovered_id == ID_TOGGLE_IDLE_BL, u.bios_ready);
    c.DrawTextStr(L"Backlight",
                  MakeRect(x1 - 126.0f, c1.top + 10.0f, x1 - 64.0f, c1.top + 28.0f),
                  FontRole::Small, palette::Hex(palette::kTextMuted), TextAlign::Trailing);
    c.DrawToggle(ID_TOGGLE_BACKLIGHT,
                 MakeRect(x1 - 58.0f, c1.top + 10.0f, x1 - 16.0f, c1.top + 30.0f),
                 u.backlight.enabled, st.hovered_id == ID_TOGGLE_BACKLIGHT, true);

    c.DrawKeyboardVisualizer(
        MakeRect(x0 + 16.0f, c1.top + 36.0f, x1 - 16.0f, c1.bottom - 14.0f),
        st.displayed_colors,
        u.backlight.enabled,
        u.bios_ready ? u.caps.wmi_rgb_zone_count : 4,
        ID_KB_ZONE_BASE,
        st.hovered_id,
        true);

    UiRect c2 = MakeRect(x0, 264.0f, x1, 358.0f);
    c.DrawCard(c2);

    bool one_zone = (u.bios_ready && u.caps.wmi_rgb_zone_count == 1) || (!u.bios_ready && u.has_hid_lamp);
    if (one_zone) {
        int id = ID_SWATCH_ZONE_BASE;
        RgbColor zc = st.displayed_colors.zones[0];
        UiRect r = MakeRect(x0 + 16.0f, c2.top + 12.0f, x1 - 16.0f, c2.top + 46.0f);
        c.AddHit(id, r, true, false);
        c.FillRoundRect(r, 8.0f, palette::Hex(st.hovered_id == id ? palette::kBgHover : palette::kBgControl));
        c.StrokeRoundRect(r, 8.0f, palette::FromRgb(zc, 0.85f), 1.3f);
        c.FillCircle(r.left + 20.0f, (r.top + r.bottom) * 0.5f, 8.0f, palette::FromRgb(zc));
        c.DrawTextStr(L"All Keys   " + FormatHexColor(zc) + L"   (Click to pick color)",
                      MakeRect(r.left + 38.0f, r.top, r.right - 12.0f, r.bottom),
                      FontRole::SmallBold, palette::Hex(palette::kTextPrimary));
    } else {
        const int order[4] = {2, 3, 1, 0};
        const wchar_t* names[4] = {L"Left", L"WASD", L"Center", L"Right"};
        float sw_w = (cw - 32.0f - 24.0f) / 4.0f;
        for (int i = 0; i < 4; ++i) {
            int z = order[i];
            int id = ID_SWATCH_ZONE_BASE + z;
            RgbColor zc = st.displayed_colors.zones[z];
            float sx = x0 + 16.0f + i * (sw_w + 8.0f);
            UiRect r = MakeRect(sx, c2.top + 12.0f, sx + sw_w, c2.top + 46.0f);
            c.AddHit(id, r, true, false);
            bool hov = (st.hovered_id == id || st.hovered_id == ID_KB_ZONE_BASE + z);
            c.FillRoundRect(r, 8.0f, palette::Hex(hov ? palette::kBgHover : palette::kBgControl));
            c.StrokeRoundRect(r, 8.0f, palette::FromRgb(zc, hov ? 1.0f : 0.75f), hov ? 1.5f : 1.0f);
            c.FillCircle(r.left + 16.0f, (r.top + r.bottom) * 0.5f, 7.0f, palette::FromRgb(zc));
            c.DrawTextStr(names[i], MakeRect(r.left + 30.0f, r.top + 3.0f, r.right - 8.0f, r.top + 19.0f),
                          FontRole::SmallBold, palette::Hex(palette::kTextPrimary));
            c.DrawTextStr(FormatHexColor(zc),
                          MakeRect(r.left + 30.0f, r.top + 17.0f, r.right - 8.0f, r.bottom - 2.0f),
                          FontRole::Mono, palette::Hex(palette::kTextMuted));
        }
    }

    c.DrawTextStr(L"Brightness: " + std::to_wstring(u.backlight.brightness) + L"%",
                  MakeRect(x0 + 16.0f, c2.top + 56.0f, x0 + 132.0f, c2.bottom - 8.0f),
                  FontRole::SmallBold, palette::Hex(palette::kTextMuted));
    c.DrawSlider(ID_SLIDER_BRIGHT,
                 MakeRect(x0 + 134.0f, c2.top + 56.0f, x1 - 16.0f, c2.bottom - 8.0f),
                 static_cast<float>(u.backlight.brightness) / 100.0f,
                 st.hovered_id == ID_SLIDER_BRIGHT, st.dragging_slider_id == ID_SLIDER_BRIGHT,
                 true, palette::Hex(palette::kCyan));

    UiRect c3 = MakeRect(x0, 370.0f, x1, 568.0f);
    c.DrawCard(c3, L"LIVE ANIMATIONS & PRESETS");

    if (st.anim_cfg.effect == RgbEffect::ThermalVitals) {
        RgbColor tc = TemperatureToColor(u.last_temp_c);
        c.FillCircle(x1 - 140.0f, c3.top + 19.0f, 4.5f, palette::FromRgb(tc));
        c.DrawTextStr(L"Live Sensor: " + std::to_wstring(u.last_temp_c) + L"\u00B0C",
                      MakeRect(x1 - 130.0f, c3.top + 10.0f, x1 - 16.0f, c3.top + 28.0f),
                      FontRole::SmallBold, palette::FromRgb(tc));
    }

    float r1_w = (cw - 32.0f - 32.0f) / 5.0f;
    for (int i = 0; i < 5; ++i) {
        RgbEffect eff = static_cast<RgbEffect>(i);
        int id = ID_ANIM_BASE + i;
        float bx = x0 + 16.0f + i * (r1_w + 8.0f);
        c.DrawButton(id, MakeRect(bx, c3.top + 36.0f, bx + r1_w, c3.top + 68.0f),
                     RgbEffectName(eff), st.anim_cfg.effect == eff, st.hovered_id == id);
    }
    float r2_w = (cw - 32.0f - 24.0f) / 4.0f;
    for (int i = 5; i < 9; ++i) {
        RgbEffect eff = static_cast<RgbEffect>(i);
        int id = ID_ANIM_BASE + i;
        float bx = x0 + 16.0f + (i - 5) * (r2_w + 8.0f);
        UiColor acc = (eff == RgbEffect::ThermalVitals)
                          ? palette::FromRgb(TemperatureToColor(u.last_temp_c))
                          : palette::Hex(palette::kAccent);
        c.DrawButton(id, MakeRect(bx, c3.top + 76.0f, bx + r2_w, c3.top + 108.0f),
                     RgbEffectName(eff), st.anim_cfg.effect == eff, st.hovered_id == id,
                     true, false, acc);
    }

    c.DrawTextStr(L"Speed: " + std::to_wstring(st.anim_cfg.speed) + L"%",
                  MakeRect(x0 + 16.0f, c3.top + 118.0f, x0 + 104.0f, c3.top + 146.0f),
                  FontRole::SmallBold, palette::Hex(palette::kTextMuted));
    c.DrawSlider(ID_SLIDER_SPEED,
                 MakeRect(x0 + 106.0f, c3.top + 118.0f, x1 - 122.0f, c3.top + 146.0f),
                 static_cast<float>(st.anim_cfg.speed - 5) / 95.0f,
                 st.hovered_id == ID_SLIDER_SPEED, st.dragging_slider_id == ID_SLIDER_SPEED,
                 true, palette::Hex(palette::kAccent));
    c.DrawButton(ID_BTN_REVERSE,
                 MakeRect(x1 - 112.0f, c3.top + 118.0f, x1 - 16.0f, c3.top + 146.0f),
                 st.anim_cfg.reverse ? L"Reverse: ON" : L"Reverse",
                 st.anim_cfg.reverse, st.hovered_id == ID_BTN_REVERSE, true, false,
                 palette::Hex(palette::kCyan));

    c.DrawTextStr(L"Presets:",
                  MakeRect(x0 + 16.0f, c3.top + 156.0f, x0 + 78.0f, c3.bottom - 10.0f),
                  FontRole::SmallBold, palette::Hex(palette::kTextDim));
    const wchar_t* pnames[6] = {L"OMEN", L"Red", L"Cyber", L"Vapor", L"White", L"Sync All"};
    float p_x0 = x0 + 80.0f;
    float p_w = (x1 - 16.0f - p_x0 - 30.0f) / 6.0f;
    for (int i = 0; i < 6; ++i) {
        int id = ID_PRESET_BASE + i;
        float px = p_x0 + i * (p_w + 6.0f);
        c.DrawButton(id, MakeRect(px, c3.top + 156.0f, px + p_w, c3.bottom - 10.0f),
                     pnames[i], false, st.hovered_id == id);
    }
}

void RenderPageDevice(AppState& st, float x0, float x1) {
    auto& c = st.canvas;
    const auto& u = st.ui;
    float cw = x1 - x0;

    UiRect c1 = MakeRect(x0, 62.0f, x1, 168.0f);
    c.DrawCard(c1, L"PROCESSOR (CPU)");
    std::wstring cpu_load = L"Live Load: " + FormatFloat1(std::max(0.0, u.tel.cpu_usage_pct)) + L"%";
    c.DrawTextStr(cpu_load, MakeRect(x1 - 180.0f, c1.top + 10.0f, x1 - 16.0f, c1.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(palette::kCyan), TextAlign::Trailing);

    std::wstring cpu_title = u.sys_info.cpu_name.empty() ? L"Detecting processor..." : u.sys_info.cpu_name;
    c.DrawTextStr(cpu_title, MakeRect(x0 + 16.0f, c1.top + 32.0f, x1 - 16.0f, c1.top + 56.0f),
                  FontRole::BodyBold, palette::Hex(palette::kTextPrimary));

    const struct { const wchar_t* k; std::wstring v; } cpu_pills[4] = {
        {L"CORES / THREADS", std::to_wstring(u.sys_info.cpu_cores) + L"C / " + std::to_wstring(u.sys_info.cpu_threads) + L"T"},
        {L"BASE CLOCK", u.sys_info.cpu_max_mhz > 0 ? (FormatFloat1(u.sys_info.cpu_max_mhz / 1000.0) + L" GHz") : L"-"},
        {L"L2 CACHE", u.sys_info.cpu_l2_kb >= 1024 ? (std::to_wstring(u.sys_info.cpu_l2_kb / 1024) + L" MB") : (std::to_wstring(u.sys_info.cpu_l2_kb) + L" KB")},
        {L"L3 CACHE", u.sys_info.cpu_l3_kb >= 1024 ? (std::to_wstring(u.sys_info.cpu_l3_kb / 1024) + L" MB") : (std::to_wstring(u.sys_info.cpu_l3_kb) + L" KB")},
    };
    float pw = (cw - 32.0f - 24.0f) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        float px = x0 + 16.0f + i * (pw + 8.0f);
        UiRect pr = MakeRect(px, c1.top + 60.0f, px + pw, c1.bottom - 10.0f);
        c.FillRoundRect(pr, 8.0f, palette::Hex(palette::kBgControl));
        c.DrawTextStr(cpu_pills[i].k, MakeRect(pr.left + 10.0f, pr.top + 4.0f, pr.right - 8.0f, pr.top + 18.0f),
                      FontRole::Small, palette::Hex(palette::kTextDim));
        c.DrawTextStr(cpu_pills[i].v, MakeRect(pr.left + 10.0f, pr.top + 18.0f, pr.right - 8.0f, pr.bottom - 2.0f),
                      FontRole::SmallBold, palette::Hex(palette::kTextPrimary));
    }

    UiRect c2 = MakeRect(x0, 178.0f, x1, 312.0f);
    c.DrawCard(c2, L"GRAPHICS & DISPLAY");
    if (u.disp_info.width > 0) {
        std::wstring dstr = L"Panel: " + std::to_wstring(u.disp_info.width) + L" \u00D7 " +
                            std::to_wstring(u.disp_info.height) + L" @ " +
                            std::to_wstring(u.disp_info.current_hz) + L" Hz";
        c.DrawTextStr(dstr, MakeRect(x1 - 260.0f, c2.top + 10.0f, x1 - 16.0f, c2.top + 28.0f),
                      FontRole::SmallBold, palette::Hex(palette::kCyan), TextAlign::Trailing);
    }

    struct GpuRow { std::wstring name; std::wstring badge; std::wstring detail; uint32_t dot_hex; };
    std::vector<GpuRow> rows;
    for (const auto& ga : u.sys_info.gpu_adapters) {
        bool is_nv = (ga.name.find(L"NVIDIA") != std::wstring::npos || ga.name.find(L"RTX") != std::wstring::npos ||
                      ga.name.find(L"GTX") != std::wstring::npos);
        GpuRow gr{};
        gr.name = ga.name;
        if (is_nv && u.tel.nv.available) {
            gr.dot_hex = palette::kGreen;
            gr.badge = std::to_wstring(u.tel.nv.temp_c) + L"\u00B0C \u2022 " +
                       FormatFloat1(std::max(0.0, u.tel.nv.power_watts)) + L" W \u2022 " +
                       FormatFloat1(static_cast<double>(u.tel.nv.vram_total_mb) / 1024.0) + L" GB VRAM";
            gr.detail = L"Driver " + (u.tel.nv.driver_version.empty() ? ga.driver_version : u.tel.nv.driver_version);
            if (u.tel.nv.core_clock_mhz > 0) gr.detail += L" \u2022 Core " + std::to_wstring(u.tel.nv.core_clock_mhz) + L" MHz";
            if (u.tel.nv.mem_clock_mhz > 0) gr.detail += L" \u2022 Mem " + std::to_wstring(u.tel.nv.mem_clock_mhz) + L" MHz";
            if (u.tel.nv.power_limit_watts > 0.0) {
                gr.detail += L" \u2022 Limit " + std::to_wstring(static_cast<int>(std::round(u.tel.nv.power_limit_watts))) + L" W";
            }
            rows.insert(rows.begin(), std::move(gr));
        } else if (is_nv && u.tel.nv.sleeping) {
            gr.dot_hex = palette::kGreen;
            gr.badge = L"Sleeping (D3) \u2022 0 W";
            gr.detail = L"Driver " + (u.tel.nv.driver_version.empty() ? ga.driver_version : u.tel.nv.driver_version) +
                        L" \u2022 Hybrid power saving (idle)";
            rows.insert(rows.begin(), std::move(gr));
        } else {
            gr.dot_hex = palette::kCyan;
            gr.badge = ga.adapter_ram_mb >= 1024
                           ? (FormatFloat1(static_cast<double>(ga.adapter_ram_mb) / 1024.0) + L" GB")
                           : (std::to_wstring(ga.adapter_ram_mb) + L" MB Dedicated");
            gr.detail = L"Driver " + ga.driver_version;
            if (u.bios_ready && u.caps.gpu_switcher_supported) {
                gr.detail += L" \u2022 BIOS MUX: " + std::wstring(GpuModeName(u.current_gpu_mode));
            }
            rows.push_back(std::move(gr));
        }
    }
    for (size_t i = 0; i < rows.size() && i < 2; ++i) {
        float ry = c2.top + 36.0f + static_cast<float>(i) * 46.0f;
        UiRect rr = MakeRect(x0 + 16.0f, ry, x1 - 16.0f, ry + 40.0f);
        c.FillRoundRect(rr, 8.0f, palette::Hex(palette::kBgControl));
        c.FillCircle(rr.left + 13.0f, rr.top + 13.0f, 3.8f, palette::Hex(rows[i].dot_hex));
        c.DrawTextStr(rows[i].name, MakeRect(rr.left + 24.0f, rr.top + 4.0f, rr.right - 230.0f, rr.top + 22.0f),
                      FontRole::SmallBold, palette::Hex(palette::kTextPrimary));
        c.DrawTextStr(rows[i].badge, MakeRect(rr.right - 235.0f, rr.top + 4.0f, rr.right - 10.0f, rr.top + 22.0f),
                      FontRole::SmallBold, palette::Hex(rows[i].dot_hex), TextAlign::Trailing);
        c.DrawTextStr(rows[i].detail, MakeRect(rr.left + 24.0f, rr.top + 21.0f, rr.right - 10.0f, rr.bottom - 3.0f),
                      FontRole::Small, palette::Hex(palette::kTextMuted));
    }
    if (rows.empty()) {
        c.DrawTextStr(L"Detecting display adapters...",
                      MakeRect(x0 + 16.0f, c2.top + 40.0f, x1 - 16.0f, c2.bottom - 10.0f),
                      FontRole::Small, palette::Hex(palette::kTextDim));
    }

    UiRect c3 = MakeRect(x0, 322.0f, x1, 434.0f);
    c.DrawCard(c3, L"MEMORY (RAM)");
    uint64_t total_dimm_gb = 0;
    for (const auto& m : u.sys_info.memory_modules) total_dimm_gb += m.capacity_mb / 1024ULL;
    std::wstring ram_hdr = (total_dimm_gb > 0 ? std::to_wstring(total_dimm_gb) + L" GB " : L"");
    if (!u.sys_info.memory_modules.empty()) {
        ram_hdr += u.sys_info.memory_modules[0].memory_type;
        if (u.sys_info.memory_modules[0].speed_mhz > 0) {
            ram_hdr += L" @ " + std::to_wstring(u.sys_info.memory_modules[0].speed_mhz) + L" MT/s";
        }
        ram_hdr += L" \u2022 ";
    }
    ram_hdr += std::to_wstring(u.tel.ram_load_pct) + L"% Used (" +
               FormatFloat1(static_cast<double>(u.tel.ram_used_mb) / 1024.0) + L" / " +
               FormatFloat1(static_cast<double>(u.tel.ram_total_mb) / 1024.0) + L" GB)";
    if (u.caps.memory_xmp.valid) {
        ram_hdr += u.caps.memory_xmp.hp_certified ? L" \u2022 XMP Certified" : L" \u2022 XMP";
        if (!u.caps.memory_xmp.speeds_mhz.empty()) {
            ram_hdr += L" (" + std::to_wstring(u.caps.memory_xmp.speeds_mhz.back()) + L" MHz)";
        }
    }
    c.DrawTextStr(ram_hdr, MakeRect(x0 + 130.0f, c3.top + 10.0f, x1 - 16.0f, c3.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(0xA855F7), TextAlign::Trailing);

    size_t dimms = std::min<size_t>(u.sys_info.memory_modules.size(), 4);
    if (dimms > 0) {
        size_t cols = (dimms > 2) ? 2 : dimms;
        float dw = (cw - 32.0f - (cols > 1 ? 10.0f : 0.0f)) / static_cast<float>(cols);
        float dh = (dimms > 2) ? 31.0f : 62.0f;
        for (size_t i = 0; i < dimms; ++i) {
            const auto& m = u.sys_info.memory_modules[i];
            size_t col = i % cols;
            size_t row = i / cols;
            float dx = x0 + 16.0f + static_cast<float>(col) * (dw + 10.0f);
            float dy = c3.top + 36.0f + static_cast<float>(row) * (dh + 6.0f);
            UiRect dr = MakeRect(dx, dy, dx + dw, dy + dh);
            c.FillRoundRect(dr, 8.0f, palette::Hex(palette::kBgControl));
            std::wstring l1 = (m.slot.empty() ? (L"DIMM " + std::to_wstring(i + 1)) : m.slot) +
                              L"  \u2022  " + std::to_wstring(m.capacity_mb / 1024ULL) + L" GB " + m.memory_type;
            std::wstring l2 = (m.speed_mhz > 0 ? (std::to_wstring(m.speed_mhz) + L" MT/s") : L"");
            if (!m.manufacturer.empty()) l2 += (l2.empty() ? L"" : L" \u2022 ") + m.manufacturer;
            if (!m.part_number.empty()) l2 += L" " + m.part_number;
            if (dimms > 2) {
                c.DrawTextStr(l1 + L" (" + std::to_wstring(m.speed_mhz) + L" MT/s)",
                              MakeRect(dr.left + 10.0f, dr.top, dr.right - 8.0f, dr.bottom),
                              FontRole::Small, palette::Hex(palette::kTextPrimary));
            } else {
                c.DrawTextStr(l1, MakeRect(dr.left + 12.0f, dr.top + 8.0f, dr.right - 10.0f, dr.top + 28.0f),
                              FontRole::SmallBold, palette::Hex(palette::kTextPrimary));
                c.DrawTextStr(l2, MakeRect(dr.left + 12.0f, dr.top + 30.0f, dr.right - 10.0f, dr.bottom - 8.0f),
                              FontRole::Mono, palette::Hex(palette::kTextMuted));
            }
        }
    } else {
        c.DrawTextStr(L"Detecting physical memory DIMMs...",
                      MakeRect(x0 + 16.0f, c3.top + 40.0f, x1 - 16.0f, c3.bottom - 10.0f),
                      FontRole::Small, palette::Hex(palette::kTextDim));
    }

    float mid_gap = 12.0f;
    float half_w = (cw - mid_gap) * 0.5f;
    UiRect c4l = MakeRect(x0, 444.0f, x0 + half_w, 570.0f);
    UiRect c4r = MakeRect(x0 + half_w + mid_gap, 444.0f, x1, 570.0f);
    c.DrawCard(c4l, L"STORAGE DRIVES");
    c.DrawCard(c4r, L"PLATFORM & OS");

    size_t drv_n = std::min<size_t>(u.sys_info.storage_drives.size(), 3);
    for (size_t i = 0; i < drv_n; ++i) {
        const auto& d = u.sys_info.storage_drives[i];
        float dy = c4l.top + 36.0f + static_cast<float>(i) * 28.0f;
        std::wstring sz = d.size_gb >= 1000
                              ? (FormatFloat1(static_cast<double>(d.size_gb) / 1000.0) + L" TB")
                              : (std::to_wstring(d.size_gb) + L" GB");
        c.DrawTextStr(d.model, MakeRect(c4l.left + 14.0f, dy, c4l.right - 76.0f, dy + 22.0f),
                      FontRole::SmallBold, palette::Hex(palette::kTextPrimary));
        c.DrawTextStr(sz, MakeRect(c4l.right - 74.0f, dy, c4l.right - 14.0f, dy + 22.0f),
                      FontRole::Mono, palette::Hex(palette::kCyan), TextAlign::Trailing);
    }
    if (drv_n == 0) {
        c.DrawTextStr(L"Detecting storage drives...",
                      MakeRect(c4l.left + 14.0f, c4l.top + 38.0f, c4l.right - 14.0f, c4l.bottom - 10.0f),
                      FontRole::Small, palette::Hex(palette::kTextDim));
    }

    auto draw_pr = [&](float ry, const wchar_t* k, const std::wstring& v) {
        c.DrawTextStr(k, MakeRect(c4r.left + 14.0f, ry, c4r.left + 84.0f, ry + 20.0f),
                      FontRole::SmallBold, palette::Hex(palette::kTextDim));
        c.DrawTextStr(v, MakeRect(c4r.left + 84.0f, ry, c4r.right - 14.0f, ry + 20.0f),
                      FontRole::Small, palette::Hex(palette::kTextPrimary));
    };
    std::wstring os_line = u.sys_info.os_caption;
    if (!u.sys_info.os_build.empty()) os_line += L" (" + u.sys_info.os_build + L")";
    std::wstring bios_line = u.sys_info.bios_version + L" \u2022 Board " + u.sys_info.baseboard_product;
    if (u.caps.design.valid && u.caps.design.shipping_adapter_watts > 0) {
        bios_line += L" \u2022 " + std::to_wstring(u.caps.design.shipping_adapter_watts) + L"W";
    }
    std::wstring pwr_line = L"Up " + FormatUptime();
    if (u.tel.battery_pct >= 0) {
        pwr_line += L" \u2022 " + std::wstring(u.tel.on_ac_power ? L"AC " : L"Bat ") +
                    std::to_wstring(u.tel.battery_pct) + L"%";
    }
    draw_pr(c4r.top + 34.0f, L"Model", u.sys_info.model);
    draw_pr(c4r.top + 56.0f, L"BIOS", bios_line);
    draw_pr(c4r.top + 78.0f, L"OS", os_line);
    draw_pr(c4r.top + 100.0f, L"Status", pwr_line);
}

void RenderPageGpuMux(AppState& st, float x0, float x1) {
    auto& c = st.canvas;
    const auto& u = st.ui;
    float cw = x1 - x0;

    // Card 1: BIOS GPU Switcher (MUX)
    UiRect c1 = MakeRect(x0, 62.0f, x1, 236.0f);
    c.DrawCard(c1, L"BIOS GPU SWITCHER (MUX)");

    std::wstring cur_gpu = L"Current BIOS: ";
    if (!u.bios_ready) cur_gpu += L"Admin required";
    else if (!u.caps.gpu_switcher_supported) cur_gpu += L"Not supported";
    else cur_gpu += GpuModeName(u.current_gpu_mode);
    c.DrawTextStr(cur_gpu, MakeRect(x1 - 240.0f, c1.top + 10.0f, x1 - 16.0f, c1.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(palette::kCyan), TextAlign::Trailing);

    std::wstring gpus_str = L"Active Adapters: ";
    if (u.sys_info.gpus.empty()) gpus_str += L"(detecting...)";
    else {
        for (size_t i = 0; i < u.sys_info.gpus.size(); ++i) {
            if (i > 0) gpus_str += L"  +  ";
            gpus_str += u.sys_info.gpus[i];
        }
    }
    c.DrawTextStr(gpus_str, MakeRect(x0 + 16.0f, c1.top + 31.0f, x1 - 16.0f, c1.top + 49.0f),
                  FontRole::Small, palette::Hex(palette::kTextMuted));

    const struct { int id; GpuMode mode; const wchar_t* title; const wchar_t* sub; } gmodes[4] = {
        {ID_GPU_UMA, GpuMode::Uma, L"UMA (iGPU)", L"iGPU only \u2022 max battery"},
        {ID_GPU_HYBRID, GpuMode::Hybrid, L"Hybrid", L"iGPU + dGPU MSHybrid"},
        {ID_GPU_DISCRETE, GpuMode::Discrete, L"Discrete", L"dGPU direct \u2022 max FPS"},
        {ID_GPU_OPTIMUS, GpuMode::Optimus, L"Optimus", L"Dynamic Display Switch"},
    };
    float gw = (cw - 32.0f - 30.0f) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        bool sup = u.bios_ready && IsGpuModeSupported(u.caps.gpu_support_mask, gmodes[i].mode);
        float gx = x0 + 16.0f + i * (gw + 10.0f);
        c.DrawModeCard(gmodes[i].id, MakeRect(gx, c1.top + 54.0f, gx + gw, c1.top + 116.0f),
                       gmodes[i].title, gmodes[i].sub,
                       st.selected_gpu_mode == gmodes[i].mode,
                       st.hovered_id == gmodes[i].id, sup);
    }

    c.DrawTextStr(L"Switching the hardware MUX requires a reboot to take effect.",
                  MakeRect(x0 + 16.0f, c1.bottom - 42.0f, x1 - 204.0f, c1.bottom - 12.0f),
                  FontRole::Small, palette::Hex(palette::kTextDim));
    bool can_apply_gpu = u.bios_ready && u.caps.gpu_switcher_supported &&
                         st.selected_gpu_mode != GpuMode::Unknown &&
                         st.selected_gpu_mode != u.current_gpu_mode;
    c.DrawButton(ID_BTN_GPU_APPLY, MakeRect(x1 - 192.0f, c1.bottom - 42.0f, x1 - 16.0f, c1.bottom - 14.0f),
                 L"Apply GPU Mode", false, st.hovered_id == ID_BTN_GPU_APPLY,
                 can_apply_gpu, true);

    // Card 2: Driverless NVIDIA GPU Tuning & Eco 60 FPS Cap (NVAPI)
    UiRect cn = MakeRect(x0, 246.0f, x1, 414.0f);
    c.DrawCard(cn, L"NVIDIA GPU TUNING & ECO FPS CAP (NVAPI)");

    bool has_nv = u.tel.nv.available || u.tel.nv.sleeping || u.nvapi_fps_ok || u.nvapi_clocks.available;
    std::wstring nv_badge;
    uint32_t nv_col = palette::kTextDim;
    if (!has_nv) {
        nv_badge = L"No NVIDIA GPU detected";
    } else if (u.tel.nv.sleeping && !u.tel.nv.available) {
        nv_badge = L"dGPU Sleeping (D3) \u2022 Not Woken";
        nv_col = palette::kGreen;
    } else {
        nv_badge = L"Cap: ";
        if (u.nvapi_fps_ok) {
            nv_badge += (u.nvapi_max_fps == 0) ? L"Off" : (std::to_wstring(u.nvapi_max_fps) + L" FPS");
        } else {
            nv_badge += L"-";
        }
        if (u.nvapi_clocks.available) {
            wchar_t obuf[64];
            swprintf_s(obuf, L"  \u2022  Live %+d / %+d MHz",
                       u.nvapi_clocks.core_offset_mhz, u.nvapi_clocks.mem_offset_mhz);
            nv_badge += obuf;
        }
        nv_col = u.nvapi_eco_cap_active ? palette::kAmber : palette::kCyan;
    }
    c.DrawTextStr(nv_badge, MakeRect(x0 + 275.0f, cn.top + 10.0f, x1 - 16.0f, cn.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(nv_col), TextAlign::Trailing);

    c.DrawTextStr(L"Eco 60 FPS Cap (NVIDIA Control Panel Global)",
                  MakeRect(x0 + 16.0f, cn.top + 32.0f, x1 - 80.0f, cn.top + 48.0f),
                  FontRole::BodyBold, palette::Hex(has_nv ? palette::kTextPrimary : palette::kTextMuted));
    c.DrawTextStr(L"Caps global frame rate to 60 FPS in Eco mode via NVAPI DRS and restores your previous setting on exit.",
                  MakeRect(x0 + 16.0f, cn.top + 48.0f, x1 - 80.0f, cn.top + 63.0f),
                  FontRole::Small, palette::Hex(palette::kTextMuted));
    c.DrawToggle(ID_TOGGLE_ECO_FPS_CAP, MakeRect(x1 - 66.0f, cn.top + 37.0f, x1 - 16.0f, cn.top + 59.0f),
                 st.cfg.gpu_tuning.eco_fps_cap_enabled, st.hovered_id == ID_TOGGLE_ECO_FPS_CAP, has_nv);

    c.DrawLine(x0 + 16.0f, cn.top + 68.0f, x1 - 16.0f, cn.top + 68.0f, palette::Hex(palette::kBorder, 0.7f), 1.0f);

    float half_w = (cw - 32.0f - 18.0f) * 0.5f;
    float sy = cn.top + 73.0f;
    wchar_t cbuf[48], mbuf[48];
    swprintf_s(cbuf, L"%+d MHz (-200..+250)", st.cfg.gpu_tuning.core_offset_mhz);
    swprintf_s(mbuf, L"%+d MHz (-500..+1000)", st.cfg.gpu_tuning.mem_offset_mhz);

    c.DrawTextStr(L"Core Clock Offset", MakeRect(x0 + 16.0f, sy, x0 + 16.0f + half_w * 0.52f, sy + 18.0f),
                  FontRole::BodyBold, palette::Hex(has_nv ? palette::kTextPrimary : palette::kTextDim));
    c.DrawTextStr(cbuf, MakeRect(x0 + 16.0f + half_w * 0.45f, sy, x0 + 16.0f + half_w, sy + 18.0f),
                  FontRole::SmallBold, palette::Hex(palette::kCyan), TextAlign::Trailing);
    float cfrac = static_cast<float>(std::clamp(st.cfg.gpu_tuning.core_offset_mhz, -200, 250) + 200) / 450.0f;
    c.DrawSlider(ID_SLIDER_GPU_CORE, MakeRect(x0 + 16.0f, sy + 18.0f, x0 + 16.0f + half_w, sy + 44.0f),
                 cfrac, st.hovered_id == ID_SLIDER_GPU_CORE, st.dragging_slider_id == ID_SLIDER_GPU_CORE,
                 has_nv, palette::Hex(palette::kCyan));

    float mx = x0 + 16.0f + half_w + 18.0f;
    c.DrawTextStr(L"Memory Clock Offset", MakeRect(mx, sy, mx + half_w * 0.55f, sy + 18.0f),
                  FontRole::BodyBold, palette::Hex(has_nv ? palette::kTextPrimary : palette::kTextDim));
    c.DrawTextStr(mbuf, MakeRect(mx + half_w * 0.45f, sy, mx + half_w, sy + 18.0f),
                  FontRole::SmallBold, palette::Hex(0xA855F7), TextAlign::Trailing);
    float mfrac = static_cast<float>(std::clamp(st.cfg.gpu_tuning.mem_offset_mhz, -500, 1000) + 500) / 1500.0f;
    c.DrawSlider(ID_SLIDER_GPU_MEM, MakeRect(mx, sy + 18.0f, mx + half_w, sy + 44.0f),
                 mfrac, st.hovered_id == ID_SLIDER_GPU_MEM, st.dragging_slider_id == ID_SLIDER_GPU_MEM,
                 has_nv, palette::Hex(0xA855F7));

    bool can_oc = has_nv && IsProcessElevated();
    c.DrawTextStr(IsProcessElevated()
                      ? L"Opt-in P-State 0 offsets (cleared automatically on reboot)."
                      : L"Run as Administrator to write GPU clock offsets.",
                  MakeRect(x0 + 16.0f, cn.bottom - 38.0f, x1 - 318.0f, cn.bottom - 10.0f),
                  FontRole::Small, palette::Hex(palette::kTextDim));
    c.DrawButton(ID_BTN_GPU_OC_RESET, MakeRect(x1 - 310.0f, cn.bottom - 37.0f, x1 - 224.0f, cn.bottom - 10.0f),
                 L"Reset (0)", false, st.hovered_id == ID_BTN_GPU_OC_RESET, can_oc);
    c.DrawButton(ID_BTN_GPU_OC_BOOST, MakeRect(x1 - 216.0f, cn.bottom - 37.0f, x1 - 122.0f, cn.bottom - 10.0f),
                 L"+150/+200", false, st.hovered_id == ID_BTN_GPU_OC_BOOST, can_oc);
    c.DrawButton(ID_BTN_GPU_OC_APPLY, MakeRect(x1 - 114.0f, cn.bottom - 37.0f, x1 - 16.0f, cn.bottom - 10.0f),
                 L"Apply OC", false, st.hovered_id == ID_BTN_GPU_OC_APPLY, can_oc, true);

    // Card 3: Detected BIOS & HID Capabilities
    UiRect c2 = MakeRect(x0, 424.0f, x1, 570.0f);
    c.DrawCard(c2, L"DETECTED BIOS & HID CAPABILITIES");

    float mid = x0 + cw * 0.5f;
    auto draw_kv = [&](float rx, float ry, float rw, const wchar_t* k, const std::wstring& v) {
        c.DrawTextStr(k, MakeRect(rx, ry, rx + 96.0f, ry + 20.0f),
                      FontRole::SmallBold, palette::Hex(palette::kTextDim));
        c.DrawTextStr(v, MakeRect(rx + 96.0f, ry, rx + rw, ry + 20.0f),
                      FontRole::Small, palette::Hex(palette::kTextPrimary));
    };

    float colw = (cw - 44.0f) * 0.5f;
    std::wstring mux_s = u.bios_ready ? FormatGpuSupportMask(u.caps.gpu_support_mask) : L"(Admin req.)";
    std::wstring fan_s = u.bios_ready
                             ? (std::to_wstring(u.caps.fan_count) + L" fans" +
                                (u.caps.desktop_sw_fan_supported ? L" (Desktop 0x32)" : L"") +
                                (u.caps.clean_creek_supported ? L" + CleanCreek" : L""))
                             : L"(Admin req.)";
    std::wstring kb_s = u.bios_ready ? KeyboardLightingTypeName(u.caps.kb_type) : L"(Admin req.)";
    std::wstring hid_s = std::to_wstring(u.hid_dev_count) +
                         (u.hid_dev_count == 1 ? L" HID lighting device" : L" HID lighting devices");
    std::wstring unl_s = u.bios_ready ? (u.caps.design.extreme_mode_supported ? L"Supported (BIOS L8 0x04)" : L"Not supported")
                                      : L"(Admin req.)";
    std::wstring tp_s = u.bios_ready ? ThermalPolicyVersionName(u.caps.design.thermal_policy_version) : L"(Admin req.)";
    std::wstring gp_s = u.bios_ready ? (u.caps.gpu_power_supported ? L"cTGP + Dynamic Boost (PPAB)" : L"Not supported")
                                     : L"(Admin req.)";
    std::wstring psu_s = (u.bios_ready && u.caps.design.valid)
                             ? (std::to_wstring(u.caps.design.shipping_adapter_watts) + L" W (" +
                                (u.caps.is_desktop ? L"Desktop)" : L"Laptop)"))
                             : L"(Admin req.)";
    std::wstring xmp_s = !u.bios_ready
                             ? L"(Admin req.)"
                             : (u.caps.memory_xmp.valid
                                    ? (std::wstring(u.caps.memory_xmp.hp_certified ? L"HP Certified" : L"Supported") +
                                       (!u.caps.memory_xmp.speeds_mhz.empty()
                                            ? (L" (" + std::to_wstring(u.caps.memory_xmp.speeds_mhz.back()) + L" MHz)")
                                            : L""))
                                    : L"Standard / BIOS Managed");
    std::wstring brd_s = u.sys_info.baseboard_product;
    if (u.bios_ready && u.caps.load_line_supported) {
        brd_s += L" \u2022 LLC Lvl " + std::to_wstring(u.caps.current_load_line) + L"/" +
                 std::to_wstring(u.caps.design.load_line_levels);
    }

    draw_kv(x0 + 16.0f, c2.top + 32.0f, colw, L"GPU MUX", mux_s);
    draw_kv(x0 + 16.0f, c2.top + 53.0f, colw, L"Thermal Ver", tp_s);
    draw_kv(x0 + 16.0f, c2.top + 74.0f, colw, L"Unleashed", unl_s);
    draw_kv(x0 + 16.0f, c2.top + 95.0f, colw, L"Fans", fan_s);
    draw_kv(x0 + 16.0f, c2.top + 116.0f, colw, L"GPU Power", gp_s);

    draw_kv(mid + 6.0f, c2.top + 32.0f, colw, L"Keyboard", kb_s);
    draw_kv(mid + 6.0f, c2.top + 53.0f, colw, L"USB HID", hid_s);
    draw_kv(mid + 6.0f, c2.top + 74.0f, colw, L"Memory XMP", xmp_s);
    draw_kv(mid + 6.0f, c2.top + 95.0f, colw, L"Design PSU", psu_s);
    draw_kv(mid + 6.0f, c2.top + 116.0f, colw, L"Board / LLC", brd_s);
}

void RenderPageSettings(AppState& st, float x0, float x1) {
    auto& c = st.canvas;
    const auto& u = st.ui;
    float cw = x1 - x0;

    UiRect c1 = MakeRect(x0, 62.0f, x1, 276.0f);
    c.DrawCard(c1, L"STARTUP, TRAY & APPEARANCE");

    auto draw_setting_row = [&](float ry, int toggle_id, const wchar_t* title, const wchar_t* desc,
                                bool checked, bool enabled, bool divider) {
        c.DrawTextStr(title, MakeRect(x0 + 16.0f, ry, x1 - 76.0f, ry + 18.0f),
                      FontRole::BodyBold,
                      palette::Hex(enabled ? palette::kTextPrimary : palette::kTextMuted));
        c.DrawTextStr(desc, MakeRect(x0 + 16.0f, ry + 18.0f, x1 - 76.0f, ry + 34.0f),
                      FontRole::Small, palette::Hex(palette::kTextMuted));
        c.DrawToggle(toggle_id, MakeRect(x1 - 58.0f, ry + 6.0f, x1 - 16.0f, ry + 28.0f),
                     checked, st.hovered_id == toggle_id, enabled);
        if (divider) {
            c.DrawLine(x0 + 16.0f, ry + 40.0f, x1 - 16.0f, ry + 40.0f, palette::Hex(palette::kBorder, 0.7f), 1.0f);
        }
    };

    draw_setting_row(c1.top + 34.0f, ID_TOGGLE_AUTOSTART,
                     L"Launch on Windows boot (Elevated)",
                     IsProcessElevated()
                         ? L"Starts silently in the system tray at logon"
                         : L"Requires Admin \u2022 Click Elevate to enable logon startup",
                     u.autostart_enabled, IsProcessElevated(), true);

    draw_setting_row(c1.top + 80.0f, ID_TOGGLE_CLOSE_TRAY,
                     L"Close button minimizes to system tray",
                     L"Keeps lighting, Fn+P switcher, and fan control running in the background",
                     st.cfg.close_to_tray, true, true);

    draw_setting_row(c1.top + 126.0f, ID_TOGGLE_START_MIN,
                     L"Start minimized to tray",
                     L"Hide the main window automatically whenever BadOmen is launched",
                     st.cfg.start_minimized, true, true);

    draw_setting_row(c1.top + 172.0f, ID_TOGGLE_TRANSLUCENT,
                     L"Semi-transparent Acrylic UI & Fn+P overlay",
                     L"Windows 11 translucent Acrylic backdrop",
                     st.cfg.translucent_ui, true, false);

    UiRect c2 = MakeRect(x0, 288.0f, x1, 456.0f);
    c.DrawCard(c2, L"OFFICIAL OMEN GAMING HUB COEXISTENCE");

    bool hub_disabled = u.hub_status.IsEffectivelyDisabled();
    std::wstring hub_badge = hub_disabled
                                 ? L"Disabled (Cleanly Reversible)"
                                 : (L"Active (" + std::to_wstring(u.hub_status.running_processes) + L" procs \u2022 " +
                                    std::to_wstring(u.hub_status.enabled_tasks) + L" tasks)");
    c.DrawTextStr(hub_badge, MakeRect(x0 + 260.0f, c2.top + 10.0f, x1 - 16.0f, c2.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(hub_disabled ? palette::kGreen : palette::kAmber),
                  TextAlign::Trailing);

    c.DrawTextStr(L"Disable Official OMEN Gaming Hub Background",
                  MakeRect(x0 + 16.0f, c2.top + 36.0f, x1 - 76.0f, c2.top + 56.0f),
                  FontRole::BodyBold, palette::Hex(palette::kTextPrimary));
    c.DrawTextStr(L"Stops OmenCommandCenterBackground, HPOmenCap service & OMEN tasks so OMEN Key and Fn+P",
                  MakeRect(x0 + 16.0f, c2.top + 56.0f, x1 - 76.0f, c2.top + 73.0f),
                  FontRole::Small, palette::Hex(palette::kTextMuted));
    c.DrawTextStr(L"trigger only BadOmen. Toggle off anytime to restore.",
                  MakeRect(x0 + 16.0f, c2.top + 72.0f, x1 - 76.0f, c2.top + 89.0f),
                  FontRole::Small, palette::Hex(palette::kTextDim));
    c.DrawToggle(ID_TOGGLE_DISABLE_HUB,
                 MakeRect(x1 - 58.0f, c2.top + 48.0f, x1 - 16.0f, c2.top + 70.0f),
                 hub_disabled, st.hovered_id == ID_TOGGLE_DISABLE_HUB, IsProcessElevated());

    c.DrawLine(x0 + 16.0f, c2.top + 98.0f, x1 - 16.0f, c2.top + 98.0f, palette::Hex(palette::kBorder, 0.7f), 1.0f);

    float pill_w = (cw - 32.0f - 106.0f - 24.0f) / 3.0f;
    std::wstring svc_txt = !u.hub_status.omencap_service_exists
                               ? L"Not installed"
                               : (u.hub_status.omencap_service_running
                                      ? L"Running"
                                      : (u.hub_status.omencap_service_disabled ? L"Disabled" : L"Stopped"));
    const struct { const wchar_t* k; std::wstring v; uint32_t col; } hpills[3] = {
        {L"BACKGROUND PROCS", std::to_wstring(u.hub_status.running_processes) + L" running",
         u.hub_status.running_processes == 0 ? palette::kGreen : palette::kAmber},
        {L"HPOMENCAP SERVICE", svc_txt,
         (!u.hub_status.omencap_service_running && u.hub_status.omencap_service_disabled) ? palette::kGreen : palette::kAmber},
        {L"SCHEDULED TASKS", std::to_wstring(u.hub_status.enabled_tasks) + L" on / " +
                             std::to_wstring(u.hub_status.disabled_tasks) + L" off",
         u.hub_status.enabled_tasks == 0 ? palette::kGreen : palette::kAmber},
    };
    for (int i = 0; i < 3; ++i) {
        float px = x0 + 16.0f + i * (pill_w + 8.0f);
        UiRect pr = MakeRect(px, c2.top + 108.0f, px + pill_w, c2.bottom - 12.0f);
        c.FillRoundRect(pr, 8.0f, palette::Hex(palette::kBgControl));
        c.DrawTextStr(hpills[i].k, MakeRect(pr.left + 10.0f, pr.top + 5.0f, pr.right - 8.0f, pr.top + 20.0f),
                      FontRole::Small, palette::Hex(palette::kTextDim));
        c.DrawTextStr(hpills[i].v, MakeRect(pr.left + 10.0f, pr.top + 21.0f, pr.right - 8.0f, pr.bottom - 4.0f),
                      FontRole::SmallBold, palette::Hex(hpills[i].col));
    }
    c.DrawButton(ID_BTN_HUB_RECHECK,
                 MakeRect(x1 - 114.0f, c2.top + 114.0f, x1 - 16.0f, c2.bottom - 18.0f),
                 L"Re-check", false, st.hovered_id == ID_BTN_HUB_RECHECK);

    UiRect c3 = MakeRect(x0, 468.0f, x1, 568.0f);
    c.DrawCard(c3, L"CONFIGURATION & SESSION");

    c.DrawTextStr(L"Config File: " + GetConfigFilePath(),
                  MakeRect(x0 + 16.0f, c3.top + 36.0f, x1 - 168.0f, c3.top + 56.0f),
                  FontRole::Mono, palette::Hex(palette::kTextMuted));
    std::wstring ses = std::wstring(IsProcessElevated() ? L"Privileges: Administrator (Full BIOS WMI)"
                                                        : L"Privileges: Standard User (Elevate for BIOS & Hub toggle)") +
                       L"  \u2022  Memory: " + FormatFloat1(u.working_set_mb) + L" MB";
    c.DrawTextStr(ses, MakeRect(x0 + 16.0f, c3.top + 60.0f, x1 - 168.0f, c3.bottom - 12.0f),
                  FontRole::Small, palette::Hex(palette::kTextDim));

    c.DrawButton(ID_BTN_QUIT_APP,
                 MakeRect(x1 - 152.0f, c3.top + 44.0f, x1 - 16.0f, c3.bottom - 18.0f),
                 L"Quit BadOmen", false, st.hovered_id == ID_BTN_QUIT_APP, true, false,
                 palette::Hex(palette::kAccent));
}

void RenderPageAbout(AppState& st, float x0, float x1) {
    auto& c = st.canvas;
    float cw = x1 - x0;
    const std::wstring build_id = GetAppBuildId();

    // Card 1: App identity, clickable version badge (5-click easter egg), author & website
    UiRect c1 = MakeRect(x0, 62.0f, x1, 226.0f);
    c.DrawCard(c1);

    c.DrawOmenDiamond(x0 + 48.0f, c1.top + 54.0f, 22.0f);
    c.DrawTextStr(kAppName, MakeRect(x0 + 88.0f, c1.top + 18.0f, x0 + 210.0f, c1.top + 48.0f),
                  FontRole::PageTitle, palette::Hex(palette::kTextPrimary));

    std::wstring ver_pill = std::wstring(kAppVersion) + L"  \u2022  Build " + build_id;
    c.DrawButton(ID_ABOUT_VERSION,
                 MakeRect(x0 + 206.0f, c1.top + 22.0f, x0 + 420.0f, c1.top + 46.0f),
                 ver_pill, false, st.hovered_id == ID_ABOUT_VERSION, true, false,
                 palette::Hex(palette::kAccent));

    c.DrawTextStr(L"Lightweight native control hub for HP OMEN and HP Victus laptops.",
                  MakeRect(x0 + 88.0f, c1.top + 54.0f, x1 - 16.0f, c1.top + 74.0f),
                  FontRole::Body, palette::Hex(palette::kTextPrimary));
    c.DrawTextStr(L"Controls performance profiles, custom fan curves, BIOS power limits, RGB lighting, GPU MUX, and monitors.",
                  MakeRect(x0 + 88.0f, c1.top + 74.0f, x1 - 16.0f, c1.top + 96.0f),
                  FontRole::Small, palette::Hex(palette::kTextMuted));

    c.DrawLine(x0 + 16.0f, c1.bottom - 52.0f, x1 - 16.0f, c1.bottom - 52.0f, palette::Hex(palette::kBorder, 0.7f), 1.0f);
    c.DrawTextStr(L"Made by " + std::wstring(kAuthorName),
                  MakeRect(x0 + 16.0f, c1.bottom - 44.0f, x0 + 130.0f, c1.bottom - 12.0f),
                  FontRole::BodyBold, palette::Hex(palette::kTextPrimary));
    c.DrawTextStr(kAuthorWebsite,
                  MakeRect(x0 + 126.0f, c1.bottom - 44.0f, x1 - 344.0f, c1.bottom - 12.0f),
                  FontRole::Mono, palette::Hex(palette::kCyan));
    c.DrawButton(ID_ABOUT_DONATE,
                 MakeRect(x1 - 332.0f, c1.bottom - 42.0f, x1 - 176.0f, c1.bottom - 12.0f),
                 L"Buy Me a Coffee", false, st.hovered_id == ID_ABOUT_DONATE, true, false,
                 palette::Hex(palette::kAmber));
    c.DrawButton(ID_ABOUT_WEBSITE,
                 MakeRect(x1 - 168.0f, c1.bottom - 42.0f, x1 - 16.0f, c1.bottom - 12.0f),
                 L"Visit Website", false, st.hovered_id == ID_ABOUT_WEBSITE, true, true);

    // Card 2: Contact & social links (2x2 clickable grid)
    UiRect c2 = MakeRect(x0, 238.0f, x1, 456.0f);
    c.DrawCard(c2, L"CONTACT & LINKS");

    const struct {
        int id;
        const wchar_t* title;
        const wchar_t* sub;
        uint32_t accent;
    } links[4] = {
        {ID_ABOUT_GITHUB,   L"GitHub  (codefl0w)",    L"Repositories, code & public contributions", palette::kTextPrimary},
        {ID_ABOUT_TWITTER,  L"X / Twitter  (@codefl0w_)", L"Random thoughts or projects",     palette::kCyan},
        {ID_ABOUT_TELEGRAM, L"Telegram  (@codefl0w)", L"Ask me whatever you want!",             0x38BDF8},
        {ID_ABOUT_EMAIL,    L"Proton Mail",           L"fl0w_dev@protonmail.com",                   0xA855F7},
    };
    float lw = (cw - 32.0f - 12.0f) * 0.5f;
    float lh = 76.0f;
    for (int i = 0; i < 4; ++i) {
        int col = i % 2;
        int row = i / 2;
        float lx = x0 + 16.0f + static_cast<float>(col) * (lw + 12.0f);
        float ly = c2.top + 38.0f + static_cast<float>(row) * (lh + 12.0f);
        c.DrawModeCard(links[i].id, MakeRect(lx, ly, lx + lw, ly + lh),
                       links[i].title, links[i].sub, false, st.hovered_id == links[i].id,
                       true, palette::Hex(links[i].accent));
    }

    // Card 3: Build details
    UiRect c3 = MakeRect(x0, 468.0f, x1, 568.0f);
    c.DrawCard(c3, L"BUILD DETAILS");

    const struct { const wchar_t* k; std::wstring v; } binfo[4] = {
        {L"VERSION", kAppVersion},
        {L"BUILD ID", build_id},
        {L"AUTHOR", kAuthorName},
        {L"WHY?", L"RAM is expensive :("},
    };
    float pw = (cw - 32.0f - 24.0f) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        float px = x0 + 16.0f + static_cast<float>(i) * (pw + 8.0f);
        UiRect pr = MakeRect(px, c3.top + 38.0f, px + pw, c3.bottom - 14.0f);
        c.FillRoundRect(pr, 8.0f, palette::Hex(palette::kBgControl));
        c.DrawTextStr(binfo[i].k, MakeRect(pr.left + 10.0f, pr.top + 5.0f, pr.right - 8.0f, pr.top + 20.0f),
                      FontRole::Small, palette::Hex(palette::kTextDim));
        c.DrawTextStr(binfo[i].v, MakeRect(pr.left + 10.0f, pr.top + 21.0f, pr.right - 8.0f, pr.bottom - 4.0f),
                      FontRole::Mono, palette::Hex(palette::kTextPrimary));
    }
}

void RenderPagePerfPower(AppState& st, float x0, float x1) {
    auto& c = st.canvas;
    const auto& u = st.ui;
    float cw = x1 - x0;

    // Card 1: BIOS CPU Power Limits (PL1 / PL2 / PL4 / IccMax in clean 2x2 grid)
    UiRect c1 = MakeRect(x0, 62.0f, x1, 256.0f);
    c.DrawCard(c1, L"BIOS CPU POWER LIMITS");

    std::wstring pwr_fmt = u.bios_ready
                               ? (u.caps.design.two_byte_power_limit_supported ? L"2-Byte BIOS (0x37)" : L"1-Byte BIOS (0x29)")
                               : L"Admin required";
    if (u.bios_ready && u.power_diag.has_power_data && u.power_diag.pl4_watts > 0) {
        pwr_fmt += L"  \u2022  Live PL4: " + std::to_wstring(u.power_diag.pl4_watts) + L" W";
    }
    c.DrawTextStr(pwr_fmt, MakeRect(x0 + 220.0f, c1.top + 10.0f, x1 - 16.0f, c1.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(u.bios_ready ? palette::kCyan : palette::kTextDim),
                  TextAlign::Trailing);

    uint16_t psu = u.caps.design.shipping_adapter_watts;
    bool two_b = u.caps.design.two_byte_power_limit_supported;
    uint16_t max_pl1 = (psu >= 100) ? std::min<uint16_t>(200, static_cast<uint16_t>(psu - 30)) : 160;
    uint16_t max_pl2 = (psu >= 100) ? std::min<uint16_t>(240, psu) : 200;
    uint16_t max_pl4 = two_b ? 300 : 254;

    const struct {
        int id;
        const wchar_t* label;
        const wchar_t* unit;
        uint16_t val;
        uint16_t min_v;
        uint16_t max_v;
        uint32_t col;
    } sliders[4] = {
        {ID_SLIDER_PL1, L"PL1 Sustained", L" W", st.cfg.bios_power.pl1_watts, 15, max_pl1, palette::kCyan},
        {ID_SLIDER_PL2, L"PL2 Burst", L" W", st.cfg.bios_power.pl2_watts, 25, max_pl2, palette::kAmber},
        {ID_SLIDER_PL4, L"PL4 Peak", L" W", st.cfg.bios_power.pl4_watts, 60, max_pl4, palette::kAccent},
        {ID_SLIDER_ICC, L"IccMax Current", L" A", st.cfg.bios_power.icc_max_amps, 60, 240, 0xA855F7},
    };

    float col_w = (cw - 32.0f - 18.0f) * 0.5f;
    for (int i = 0; i < 4; ++i) {
        int col = i % 2;
        int row = i / 2;
        float sx = x0 + 16.0f + static_cast<float>(col) * (col_w + 18.0f);
        float ry = c1.top + 36.0f + static_cast<float>(row) * 52.0f;
        c.DrawTextStr(sliders[i].label,
                      MakeRect(sx, ry, sx + col_w * 0.55f, ry + 18.0f),
                      FontRole::BodyBold,
                      palette::Hex(u.bios_ready ? palette::kTextPrimary : palette::kTextMuted));
        std::wstring vstr = std::to_wstring(sliders[i].val) + sliders[i].unit +
                            L" (" + std::to_wstring(sliders[i].min_v) + L"-" + std::to_wstring(sliders[i].max_v) + L")";
        c.DrawTextStr(vstr, MakeRect(sx + col_w * 0.45f, ry, sx + col_w, ry + 18.0f),
                      FontRole::SmallBold, palette::Hex(sliders[i].col), TextAlign::Trailing);
        float frac = (sliders[i].max_v > sliders[i].min_v)
                         ? static_cast<float>(sliders[i].val - sliders[i].min_v) /
                               static_cast<float>(sliders[i].max_v - sliders[i].min_v)
                         : 0.0f;
        c.DrawSlider(sliders[i].id, MakeRect(sx, ry + 18.0f, sx + col_w, ry + 44.0f),
                     frac, st.hovered_id == sliders[i].id, st.dragging_slider_id == sliders[i].id,
                     true, palette::Hex(sliders[i].col));
    }

    c.DrawLine(x0 + 16.0f, c1.bottom - 48.0f, x1 - 16.0f, c1.bottom - 48.0f, palette::Hex(palette::kBorder, 0.7f), 1.0f);
    if (u.bios_ready && u.caps.load_line_supported) {
        uint8_t cur_ll = (u.caps.current_load_line > 0) ? u.caps.current_load_line : u.caps.design.default_load_line;
        c.DrawTextStr(L"CPU LLC:", MakeRect(x0 + 16.0f, c1.bottom - 39.0f, x0 + 76.0f, c1.bottom - 11.0f),
                      FontRole::SmallBold, palette::Hex(palette::kTextPrimary));
        c.DrawButton(ID_BTN_LLC_DEC, MakeRect(x0 + 76.0f, c1.bottom - 38.0f, x0 + 106.0f, c1.bottom - 12.0f),
                     L"-", false, st.hovered_id == ID_BTN_LLC_DEC, cur_ll > 1);
        std::wstring ll_txt = L"Lvl " + std::to_wstring(cur_ll) + L" / " +
                              std::to_wstring(u.caps.design.load_line_levels) + L" (def " +
                              std::to_wstring(u.caps.design.default_load_line) + L")";
        c.DrawTextStr(ll_txt, MakeRect(x0 + 110.0f, c1.bottom - 39.0f, x0 + 236.0f, c1.bottom - 11.0f),
                      FontRole::SmallBold, palette::Hex(palette::kCyan), TextAlign::Center);
        c.DrawButton(ID_BTN_LLC_INC, MakeRect(x0 + 240.0f, c1.bottom - 38.0f, x0 + 270.0f, c1.bottom - 12.0f),
                     L"+", false, st.hovered_id == ID_BTN_LLC_INC, cur_ll < u.caps.design.load_line_levels);
    } else {
        c.DrawTextStr(L"Manual limits override profile defaults until Reset Stock or profile switch.",
                      MakeRect(x0 + 16.0f, c1.bottom - 40.0f, x1 - 270.0f, c1.bottom - 10.0f),
                      FontRole::Small, palette::Hex(palette::kTextDim));
    }
    c.DrawButton(ID_BTN_PWR_RESET,
                 MakeRect(x1 - 260.0f, c1.bottom - 39.0f, x1 - 154.0f, c1.bottom - 11.0f),
                 L"Reset Stock", false, st.hovered_id == ID_BTN_PWR_RESET, u.bios_ready);
    c.DrawButton(ID_BTN_PWR_APPLY,
                 MakeRect(x1 - 146.0f, c1.bottom - 39.0f, x1 - 16.0f, c1.bottom - 11.0f),
                 L"Apply to BIOS", false, st.hovered_id == ID_BTN_PWR_APPLY, u.bios_ready, true);

    // Card 2: Closed-Loop Adaptive Power Governor (IR Surface Temp, GPU Power Sharing, Battery Drain)
    UiRect cg = MakeRect(x0, 266.0f, x1, 404.0f);
    c.DrawCard(cg, L"ADAPTIVE POWER GOVERNOR (AC)");

    std::wstring gstat;
    uint32_t gcol = palette::kTextDim;
    if (!st.cfg.adaptive_power.enabled) {
        gstat = L"Disabled (Static Limits)";
    } else if (!u.bios_ready) {
        gstat = L"Admin required";
    } else if (!u.gov_active) {
        gstat = u.tel.on_ac_power ? L"Standby (Eco / Quiet)" : L"Standby (Battery)";
    } else {
        gstat = std::wstring(PowerClipReasonName(u.gov_clip_reason)) + L"  \u2022  PL1 " +
                std::to_wstring(u.gov_active_pl1) + L" W";
        gcol = (u.gov_clip_reason == PowerClipReason::None) ? palette::kGreen : palette::kAmber;
    }
    c.DrawTextStr(gstat, MakeRect(x0 + 240.0f, cg.top + 10.0f, x1 - 16.0f, cg.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(gcol), TextAlign::Trailing);

    c.DrawTextStr(L"Dynamic IR surface-temp throttling, GPU power sharing, PCH/VRM caps & battery-drain protection",
                  MakeRect(x0 + 16.0f, cg.top + 36.0f, x1 - 90.0f, cg.top + 56.0f),
                  FontRole::Small, palette::Hex(palette::kTextMuted));
    c.DrawToggle(ID_TOGGLE_ADAPTIVE_PWR,
                 MakeRect(x1 - 66.0f, cg.top + 34.0f, x1 - 16.0f, cg.top + 58.0f),
                 st.cfg.adaptive_power.enabled, st.hovered_id == ID_TOGGLE_ADAPTIVE_PWR, true);

    float gy = cg.top + 70.0f;
    float surf_frac = static_cast<float>(std::clamp<int>(st.cfg.adaptive_power.unleashed_surface_temp_c, 42, 54) - 42) / 12.0f;
    c.DrawTextStr(L"Unleashed Surface Limit",
                  MakeRect(x0 + 16.0f, gy, x0 + 16.0f + col_w * 0.65f, gy + 18.0f),
                  FontRole::BodyBold,
                  palette::Hex(st.cfg.adaptive_power.enabled ? palette::kTextPrimary : palette::kTextDim));
    c.DrawTextStr(std::to_wstring(st.cfg.adaptive_power.unleashed_surface_temp_c) + L"\u00B0C (42-54)",
                  MakeRect(x0 + 16.0f + col_w * 0.55f, gy, x0 + 16.0f + col_w, gy + 18.0f),
                  FontRole::SmallBold, palette::Hex(palette::kAmber), TextAlign::Trailing);
    c.DrawSlider(ID_SLIDER_SURF_TEMP,
                 MakeRect(x0 + 16.0f, gy + 18.0f, x0 + 16.0f + col_w, gy + 44.0f),
                 surf_frac, st.hovered_id == ID_SLIDER_SURF_TEMP,
                 st.dragging_slider_id == ID_SLIDER_SURF_TEMP,
                 st.cfg.adaptive_power.enabled, palette::Hex(palette::kAmber));

    float bx = x0 + 16.0f + col_w + 18.0f;
    float drain_frac = static_cast<float>(std::clamp<int>(st.cfg.adaptive_power.max_battery_drain_pct, 10, 40) - 10) / 30.0f;
    c.DrawTextStr(L"Max Battery Drain (AC)",
                  MakeRect(bx, gy, bx + col_w * 0.65f, gy + 18.0f),
                  FontRole::BodyBold,
                  palette::Hex(st.cfg.adaptive_power.enabled ? palette::kTextPrimary : palette::kTextDim));
    c.DrawTextStr(std::to_wstring(st.cfg.adaptive_power.max_battery_drain_pct) + L"% (floor " +
                      std::to_wstring(100 - st.cfg.adaptive_power.max_battery_drain_pct) + L"%)",
                  MakeRect(bx + col_w * 0.55f, gy, bx + col_w, gy + 18.0f),
                  FontRole::SmallBold, palette::Hex(palette::kCyan), TextAlign::Trailing);
    c.DrawSlider(ID_SLIDER_BATT_DRAIN,
                 MakeRect(bx, gy + 18.0f, bx + col_w, gy + 44.0f),
                 drain_frac, st.hovered_id == ID_SLIDER_BATT_DRAIN,
                 st.dragging_slider_id == ID_SLIDER_BATT_DRAIN,
                 st.cfg.adaptive_power.enabled, palette::Hex(palette::kCyan));

    // Card 3: CleanCreek Reverse-Fan Dust Cleaning
    UiRect c2 = MakeRect(x0, 414.0f, x1, 582.0f);
    c.DrawCard(c2, L"CLEANCREEK REVERSE-FAN CLEANING");

    bool cc_sup = u.bios_ready && (u.caps.clean_creek_supported || u.caps.legacy_clean_creek_supported);
    std::wstring cc_badge;
    uint32_t cc_col = palette::kTextDim;
    if (u.clean_creek_running) {
        cc_badge = L"Running (" + std::to_wstring(u.clean_creek_remaining_sec) + L"s left)";
        cc_col = palette::kAmber;
    } else if (!u.bios_ready) {
        cc_badge = L"Admin required";
    } else if (u.caps.clean_creek_supported) {
        cc_badge = L"Supported (Modern Reverse-Fan)";
        cc_col = palette::kGreen;
    } else if (u.caps.legacy_clean_creek_supported) {
        cc_badge = L"Supported (Legacy BIOS)";
        cc_col = palette::kGreen;
    } else {
        cc_badge = L"Not Supported by BIOS";
    }
    c.DrawTextStr(cc_badge, MakeRect(x0 + 260.0f, c2.top + 10.0f, x1 - 16.0f, c2.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(cc_col), TextAlign::Trailing);

    int cpu_t = u.tel.cpu_temp_c;
    int gpu_t = u.tel.nv.available ? u.tel.nv.temp_c : -1;
    int ir_t = u.caps.design.use_board_sensor_as_ir ? u.bios_sensors.ambient_temp_c : u.bios_sensors.ir_temp_c;
    std::wstring safety_reason;
    bool safe_ok = CheckCleanCreekSafety(u.tel.on_ac_power, cpu_t, gpu_t, ir_t, safety_reason);

    float pill_w = (cw - 32.0f - 24.0f) / 4.0f;
    const struct { const wchar_t* k; std::wstring v; uint32_t col; } cpills[4] = {
        {L"POWER", u.tel.on_ac_power ? L"AC (OK)" : L"Battery",
         u.tel.on_ac_power ? palette::kGreen : palette::kAmber},
        {L"CPU (< 75\u00B0C)",
         cpu_t > 0 ? (std::to_wstring(cpu_t) + L"\u00B0C" + (cpu_t < 75 ? L" (OK)" : L" (Warm)")) : L"N/A",
         (cpu_t < 75) ? palette::kGreen : palette::kAccentGlow},
        {L"GPU (< 65\u00B0C)",
         gpu_t > 0 ? (std::to_wstring(gpu_t) + L"\u00B0C" + (gpu_t < 65 ? L" (OK)" : L" (Warm)")) : L"Idle (OK)",
         (gpu_t < 65) ? palette::kGreen : palette::kAccentGlow},
        {L"IR (< 55\u00B0C)",
         ir_t > 0 ? (std::to_wstring(ir_t) + L"\u00B0C" + (ir_t < 55 ? L" (OK)" : L" (Warm)")) : L"N/A (OK)",
         (ir_t < 55) ? palette::kGreen : palette::kAccentGlow},
    };
    for (int i = 0; i < 4; ++i) {
        float px = x0 + 16.0f + static_cast<float>(i) * (pill_w + 8.0f);
        UiRect pr = MakeRect(px, c2.top + 34.0f, px + pill_w, c2.top + 80.0f);
        c.FillRoundRect(pr, 8.0f, palette::Hex(palette::kBgControl));
        c.DrawTextStr(cpills[i].k, MakeRect(pr.left + 10.0f, pr.top + 4.0f, pr.right - 8.0f, pr.top + 18.0f),
                      FontRole::Small, palette::Hex(palette::kTextDim));
        c.DrawTextStr(cpills[i].v, MakeRect(pr.left + 10.0f, pr.top + 20.0f, pr.right - 8.0f, pr.bottom - 4.0f),
                      FontRole::SmallBold, palette::Hex(cpills[i].col));
    }

    // Progress bar for active 15s reverse cycle
    UiRect bar = MakeRect(x0 + 16.0f, c2.top + 90.0f, x1 - 16.0f, c2.top + 102.0f);
    c.FillRoundRect(bar, 5.0f, palette::Hex(0x232838));
    if (u.clean_creek_running) {
        float prog = std::clamp(static_cast<float>(15 - u.clean_creek_remaining_sec) / 15.0f, 0.08f, 1.0f);
        c.FillRoundRect(MakeRect(bar.left, bar.top, bar.left + (bar.right - bar.left) * prog, bar.bottom),
                        5.0f, palette::Hex(palette::kCyan));
    }

    std::wstring cc_note = u.clean_creek_running
                               ? L"Reverse fan cycle active. Aborts automatically if temperatures rise or AC disconnects."
                               : (!u.bios_ready
                                      ? L"Run as Administrator to check CleanCreek support and trigger dust cleaning."
                                      : (cc_sup ? safety_reason : L"Your laptop BIOS does not expose reverse-fan hardware."));
    c.DrawTextStr(cc_note, MakeRect(x0 + 16.0f, c2.bottom - 46.0f, x1 - 208.0f, c2.bottom - 10.0f),
                  FontRole::Small, palette::Hex(palette::kTextMuted));

    bool can_cc = u.clean_creek_running || (cc_sup && safe_ok);
    c.DrawButton(ID_BTN_CLEANCREEK,
                 MakeRect(x1 - 196.0f, c2.bottom - 44.0f, x1 - 16.0f, c2.bottom - 12.0f),
                 u.clean_creek_running ? L"Stop Dust Clean" : L"Start 15s Dust Clean",
                 u.clean_creek_running, st.hovered_id == ID_BTN_CLEANCREEK, can_cc,
                 u.clean_creek_running, palette::Hex(u.clean_creek_running ? palette::kAccent : palette::kCyan));
}

void RenderPageMonitors(AppState& st, float x0, float x1) {
    auto& c = st.canvas;
    const auto& u = st.ui;
    float cw = x1 - x0;

    // Card 1: Connected External Monitors (DDC/CI)
    UiRect c1 = MakeRect(x0, 62.0f, x1, 198.0f);
    c.DrawCard(c1, L"EXTERNAL MONITORS (DDC/CI)");
    c.DrawButton(ID_BTN_MON_SCAN,
                 MakeRect(x1 - 134.0f, c1.top + 8.0f, x1 - 16.0f, c1.top + 30.0f),
                 L"Scan Monitors", false, st.hovered_id == ID_BTN_MON_SCAN, true, false,
                 palette::Hex(palette::kCyan));

    const ExternalMonitorInfo* active_mon = nullptr;
    if (!u.external_monitors.empty()) {
        int sel = std::clamp(st.selected_mon_idx, 0, static_cast<int>(u.external_monitors.size()) - 1);
        active_mon = &u.external_monitors[static_cast<size_t>(sel)];
        size_t cnt = std::min<size_t>(u.external_monitors.size(), 4);
        float mw = (cw - 32.0f - static_cast<float>(cnt - 1) * 10.0f) / static_cast<float>(cnt);
        for (size_t i = 0; i < cnt; ++i) {
            const auto& m = u.external_monitors[i];
            int id = ID_MON_SELECT_BASE + static_cast<int>(i);
            float mx = x0 + 16.0f + static_cast<float>(i) * (mw + 10.0f);
            std::wstring sub = std::to_wstring(m.width) + L"x" + std::to_wstring(m.height) +
                               L" @ " + std::to_wstring(m.refresh_hz) + L" Hz";
            if (m.has_input) sub += L" \u2022 " + std::wstring(MonitorInputName(m.input_code));
            c.DrawModeCard(id, MakeRect(mx, c1.top + 40.0f, mx + mw, c1.bottom - 14.0f),
                           m.description, sub, sel == static_cast<int>(i),
                           st.hovered_id == id, true, palette::Hex(palette::kCyan));
        }
    } else {
        std::wstring msg = u.monitors_scanned
                               ? L"No DDC/CI external monitor detected. Connect a monitor via HDMI, DisplayPort, or USB-C and click Scan."
                               : L"Scanning for DDC/CI external monitors...";
        c.DrawTextStr(msg, MakeRect(x0 + 16.0f, c1.top + 46.0f, x1 - 16.0f, c1.bottom - 14.0f),
                      FontRole::Small, palette::Hex(palette::kTextMuted));
    }

    // Card 2: Monitor Brightness, Contrast, Color Preset & Input Source
    UiRect c2 = MakeRect(x0, 210.0f, x1, 474.0f);
    c.DrawCard(c2, L"MONITOR CONTROLS");
    c.DrawTextStr(active_mon ? active_mon->description : L"No external monitor selected",
                  MakeRect(x0 + 200.0f, c2.top + 10.0f, x1 - 16.0f, c2.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(active_mon ? palette::kCyan : palette::kTextDim),
                  TextAlign::Trailing);

    bool has_b = active_mon && active_mon->has_brightness;
    uint32_t bval = has_b ? active_mon->brightness : 50;
    c.DrawTextStr(L"Brightness", MakeRect(x0 + 16.0f, c2.top + 38.0f, x0 + 180.0f, c2.top + 56.0f),
                  FontRole::BodyBold, palette::Hex(has_b ? palette::kTextPrimary : palette::kTextDim));
    c.DrawTextStr(has_b ? (std::to_wstring(bval) + L"%") : L"-",
                  MakeRect(x1 - 100.0f, c2.top + 38.0f, x1 - 16.0f, c2.top + 56.0f),
                  FontRole::SmallBold, palette::Hex(has_b ? palette::kAmber : palette::kTextDim), TextAlign::Trailing);
    c.DrawSlider(ID_SLIDER_MON_BRIGHT, MakeRect(x0 + 16.0f, c2.top + 56.0f, x1 - 16.0f, c2.top + 82.0f),
                 static_cast<float>(bval) / 100.0f,
                 st.hovered_id == ID_SLIDER_MON_BRIGHT, st.dragging_slider_id == ID_SLIDER_MON_BRIGHT,
                 has_b, palette::Hex(palette::kAmber));

    bool has_c = active_mon && active_mon->has_contrast;
    uint32_t cval = has_c ? active_mon->contrast : 50;
    c.DrawTextStr(L"Contrast", MakeRect(x0 + 16.0f, c2.top + 92.0f, x0 + 180.0f, c2.top + 110.0f),
                  FontRole::BodyBold, palette::Hex(has_c ? palette::kTextPrimary : palette::kTextDim));
    c.DrawTextStr(has_c ? (std::to_wstring(cval) + L"%") : L"-",
                  MakeRect(x1 - 100.0f, c2.top + 92.0f, x1 - 16.0f, c2.top + 110.0f),
                  FontRole::SmallBold, palette::Hex(has_c ? palette::kCyan : palette::kTextDim), TextAlign::Trailing);
    c.DrawSlider(ID_SLIDER_MON_CONTRAST, MakeRect(x0 + 16.0f, c2.top + 110.0f, x1 - 16.0f, c2.top + 136.0f),
                 static_cast<float>(cval) / 100.0f,
                 st.hovered_id == ID_SLIDER_MON_CONTRAST, st.dragging_slider_id == ID_SLIDER_MON_CONTRAST,
                 has_c, palette::Hex(palette::kCyan));

    c.DrawTextStr(L"Color Preset", MakeRect(x0 + 16.0f, c2.top + 150.0f, x0 + 130.0f, c2.top + 182.0f),
                  FontRole::SmallBold, palette::Hex(active_mon ? palette::kTextMuted : palette::kTextDim));
    const struct { const wchar_t* lbl; uint8_t code; } presets[5] = {
        {L"sRGB", 0x01}, {L"Warm", 0x05}, {L"Neutral", 0x06}, {L"Cool", 0x08}, {L"User", 0x0B},
    };
    float btn_x0 = x0 + 136.0f;
    float btn_w = (x1 - 16.0f - btn_x0 - 32.0f) / 5.0f;
    for (int i = 0; i < 5; ++i) {
        int id = ID_MON_PRESET_BASE + i;
        float bx = btn_x0 + static_cast<float>(i) * (btn_w + 8.0f);
        bool act = active_mon && active_mon->has_preset && active_mon->preset_code == presets[i].code;
        c.DrawButton(id, MakeRect(bx, c2.top + 152.0f, bx + btn_w, c2.top + 182.0f),
                     presets[i].lbl, act, st.hovered_id == id, active_mon != nullptr,
                     false, palette::Hex(palette::kCyan));
    }

    c.DrawTextStr(L"Input Source", MakeRect(x0 + 16.0f, c2.top + 200.0f, x0 + 130.0f, c2.top + 232.0f),
                  FontRole::SmallBold, palette::Hex(active_mon ? palette::kTextMuted : palette::kTextDim));
    const struct { const wchar_t* lbl; uint8_t code; } inputs[5] = {
        {L"DP 1", 0x0F}, {L"DP 2", 0x10}, {L"HDMI 1", 0x11}, {L"HDMI 2", 0x12}, {L"USB-C", 0x1B},
    };
    for (int i = 0; i < 5; ++i) {
        int id = ID_MON_INPUT_BASE + i;
        float bx = btn_x0 + static_cast<float>(i) * (btn_w + 8.0f);
        bool act = active_mon && active_mon->has_input && active_mon->input_code == inputs[i].code;
        c.DrawButton(id, MakeRect(bx, c2.top + 202.0f, bx + btn_w, c2.top + 232.0f),
                     inputs[i].lbl, act, st.hovered_id == id, active_mon != nullptr,
                     false, palette::Hex(palette::kAccent));
    }

    // Card 3: Internal Panel Refresh Rate
    UiRect c3 = MakeRect(x0, 486.0f, x1, 574.0f);
    c.DrawCard(c3, L"INTERNAL DISPLAY REFRESH RATE");
    if (u.disp_info.width > 0) {
        std::wstring dstr = std::to_wstring(u.disp_info.width) + L" \u00D7 " +
                            std::to_wstring(u.disp_info.height) + L" @ " +
                            std::to_wstring(u.disp_info.current_hz) + L" Hz";
        c.DrawTextStr(dstr, MakeRect(x1 - 240.0f, c3.top + 10.0f, x1 - 16.0f, c3.top + 28.0f),
                      FontRole::SmallBold, palette::Hex(palette::kCyan), TextAlign::Trailing);
    }
    size_t hz_n = std::min<size_t>(u.disp_info.supported_hz.size(), 8);
    if (hz_n > 0) {
        float hgap = 8.0f;
        float hw_btn = std::min(110.0f, (cw - 32.0f - hgap * (static_cast<float>(hz_n) - 1.0f)) / static_cast<float>(hz_n));
        for (size_t i = 0; i < hz_n; ++i) {
            uint32_t hz = u.disp_info.supported_hz[i];
            int id = ID_HZ_BASE + static_cast<int>(i);
            float bx = x0 + 16.0f + static_cast<float>(i) * (hw_btn + hgap);
            c.DrawButton(id, MakeRect(bx, c3.top + 38.0f, bx + hw_btn, c3.bottom - 12.0f),
                         std::to_wstring(hz) + L" Hz",
                         u.disp_info.current_hz == hz, st.hovered_id == id, true, false,
                         palette::Hex(palette::kCyan));
        }
    }
}

void RenderFrame(AppState& st, HDC paint_dc) {
    RECT rc{};
    GetClientRect(st.hwnd, &rc);
    float W = static_cast<float>(rc.right - rc.left) * 96.0f / static_cast<float>(st.dpi);
    float H = static_cast<float>(rc.bottom - rc.top) * 96.0f / static_cast<float>(st.dpi);
    if (W < 200.0f || H < 200.0f) return;

    if (!st.canvas.BeginFrame(st.hwnd, paint_dc, static_cast<float>(st.dpi), st.main_acrylic)) return;

    if (st.main_acrylic) {
        st.canvas.Clear({0.04f, 0.05f, 0.08f, 0.56f});
    } else {
        st.canvas.Clear(palette::Hex(palette::kBgApp));
    }
    RenderSidebar(st, H);

    float x0 = 224.0f;
    float x1 = W - 20.0f;

    const wchar_t* titles[8] = {
        L"Dashboard", L"Performance", L"Keyboard Lighting",
        L"Automation & HUD", L"Device Specs", L"Displays", L"Settings", L"About"
    };
    st.canvas.DrawTextStr(titles[std::clamp(st.active_page, 0, 7)],
                          MakeRect(x0, 14.0f, x0 + 220.0f, 52.0f),
                          FontRole::PageTitle, palette::Hex(palette::kTextPrimary));

    float hdr_x0 = x0 + 240.0f;
    if (st.active_page == 1) {
        st.canvas.DrawButton(ID_PERF_SUBTAB_0, MakeRect(x0 + 142.0f, 20.0f, x0 + 256.0f, 46.0f),
                             L"Profiles & Fans", st.perf_subtab == 0, st.hovered_id == ID_PERF_SUBTAB_0,
                             true, false, palette::Hex(palette::kCyan));
        st.canvas.DrawButton(ID_PERF_SUBTAB_1, MakeRect(x0 + 264.0f, 20.0f, x0 + 404.0f, 46.0f),
                             L"Power & CleanCreek", st.perf_subtab == 1, st.hovered_id == ID_PERF_SUBTAB_1,
                             true, false, palette::Hex(palette::kCyan));
        hdr_x0 = x0 + 412.0f;
    } else if (st.active_page == 5) {
        st.canvas.DrawButton(ID_DISP_SUBTAB_0, MakeRect(x0 + 114.0f, 20.0f, x0 + 216.0f, 46.0f),
                             L"GPU MUX", st.disp_subtab == 0, st.hovered_id == ID_DISP_SUBTAB_0,
                             true, false, palette::Hex(palette::kCyan));
        st.canvas.DrawButton(ID_DISP_SUBTAB_1, MakeRect(x0 + 224.0f, 20.0f, x0 + 372.0f, 46.0f),
                             L"External Monitors", st.disp_subtab == 1, st.hovered_id == ID_DISP_SUBTAB_1,
                             true, false, palette::Hex(palette::kCyan));
        hdr_x0 = x0 + 382.0f;
    }

    std::wstring hw_hdr = st.ui.sys_info.model;
    if (st.active_page == 1 || st.active_page == 5) {
        const std::wstring prefix = L"OMEN Gaming Laptop ";
        if (hw_hdr.rfind(prefix, 0) == 0) hw_hdr = L"OMEN " + hw_hdr.substr(prefix.size());
    }
    if (!st.ui.sys_info.baseboard_product.empty()) hw_hdr += L"  \u2022  Board " + st.ui.sys_info.baseboard_product;
    if (!st.ui.sys_info.bios_version.empty()) hw_hdr += L"  \u2022  BIOS " + st.ui.sys_info.bios_version;
    st.canvas.DrawTextStr(hw_hdr, MakeRect(hdr_x0, 18.0f, x1, 48.0f),
                          FontRole::Small, palette::Hex(palette::kTextMuted), TextAlign::Trailing);

    if (st.active_page == 0) RenderPageDashboard(st, x0, x1);
    else if (st.active_page == 1) {
        if (st.perf_subtab == 0) RenderPagePerformance(st, x0, x1);
        else RenderPagePerfPower(st, x0, x1);
    }
    else if (st.active_page == 2) RenderPageLighting(st, x0, x1);
    else if (st.active_page == 3) RenderPageAutomation(st, x0, x1);
    else if (st.active_page == 4) RenderPageDevice(st, x0, x1);
    else if (st.active_page == 5) {
        if (st.disp_subtab == 0) RenderPageGpuMux(st, x0, x1);
        else RenderPageMonitors(st, x0, x1);
    }
    else if (st.active_page == 6) RenderPageSettings(st, x0, x1);
    else RenderPageAbout(st, x0, x1);

    st.canvas.DrawTextStr(st.ui.status_msg, MakeRect(x0, H - 26.0f, x1 - 110.0f, H - 6.0f),
                          FontRole::Small, palette::Hex(palette::kTextMuted));
    std::wstring mem = L"RAM " + FormatFloat1(st.ui.working_set_mb) + L" MB";
    st.canvas.DrawTextStr(mem, MakeRect(x1 - 110.0f, H - 26.0f, x1, H - 6.0f),
                          FontRole::Mono, palette::Hex(palette::kTextDim), TextAlign::Trailing);

    st.canvas.EndFrame();
}

// ============================================================================
// Pointer & Slider Input Handling (100% Instant UI Thread)
// ============================================================================

void UpdateCurvePointFromPos(AppState& st, int idx, float dip_x, float dip_y, bool commit) {
    if (idx < 0 || idx >= static_cast<int>(kFanCurvePointCount)) return;
    const UiRect& p = st.curve_plot_rect;
    float pw = p.right - p.left;
    float ph = p.bottom - p.top;
    if (pw < 10.0f || ph < 10.0f) return;

    float tx = std::clamp((dip_x - p.left) / pw, 0.0f, 1.0f);
    float ty = std::clamp((p.bottom - dip_y) / ph, 0.0f, 1.0f);
    uint8_t new_t = static_cast<uint8_t>(std::lround(
        static_cast<float>(kFanCurveMinTempC) +
        tx * static_cast<float>(kFanCurveMaxTempC - kFanCurveMinTempC)));
    uint8_t new_p = static_cast<uint8_t>(std::lround(ty * 100.0f));

    FanCurvePoint before = st.cfg.fan_curve_points[static_cast<size_t>(idx)];
    MoveFanCurvePoint(st.cfg.fan_curve_points, static_cast<size_t>(idx), new_t, new_p);
    FanCurvePoint after = st.cfg.fan_curve_points[static_cast<size_t>(idx)];

    if (before != after || commit) {
        RequestRepaint(st);
        if (commit) {
            DispatchFanCurvePoints(st, true);
            SetUiStatusLocal(st, L"Fan curve point " + std::to_wstring(idx + 1) + L": " +
                                     std::to_wstring(after.temp_c) + L"\u00B0C -> " +
                                     std::to_wstring(after.fan_pct) + L"%.");
        }
    }
}

void UpdateSliderFromX(AppState& st, int slider_id, float dip_x, bool commit_hw) {
    const HitTarget* h = st.canvas.FindHit(slider_id);
    if (!h) return;
    float pad = 8.0f;
    float x0 = h->rect.left + pad;
    float x1 = h->rect.right - pad;
    if (x1 <= x0) return;
    float t = std::clamp((dip_x - x0) / (x1 - x0), 0.0f, 1.0f);

    if (slider_id == ID_SLIDER_FAN) {
        uint8_t pct = static_cast<uint8_t>(std::round(t * 100.0f));
        if (pct != st.ui.manual_fan_pct || commit_hw) {
            st.ui.manual_fan_pct = pct;
            RequestRepaint(st);
            if (commit_hw) {
                st.cfg.fan_curve_enabled = false;
                st.ui.fan_curve_active = false;
                PersistConfig(st);
                HwCmd c{};
                c.kind = HwCmdKind::SetManualFan;
                c.value = pct;
                EnqueueCmd(st, std::move(c), true);
            }
        }
    } else if (slider_id == ID_SLIDER_BRIGHT) {
        uint8_t pct = static_cast<uint8_t>(std::round(t * 100.0f));
        if (pct != st.ui.backlight.brightness || commit_hw) {
            st.ui.backlight.brightness = pct;
            st.ui.backlight.enabled = (pct > 0);
            RequestRepaint(st);
            if (commit_hw) {
                PersistConfig(st);
                HwCmd c{};
                c.kind = HwCmdKind::SetBrightness;
                c.value = pct;
                EnqueueCmd(st, std::move(c), true);
            }
        }
    } else if (slider_id == ID_SLIDER_SPEED) {
        uint8_t spd = static_cast<uint8_t>(std::clamp<int>(static_cast<int>(std::round(5.0f + t * 95.0f)), 5, 100));
        if (spd != st.anim_cfg.speed || commit_hw) {
            st.anim_cfg.speed = spd;
            RequestRepaint(st);
            HwCmd c{};
            c.kind = HwCmdKind::UpdateAnimParams;
            c.value = spd;
            c.flag = st.anim_cfg.reverse;
            EnqueueCmd(st, std::move(c), true);
            if (commit_hw) {
                PersistConfig(st);
                SetUiStatusLocal(st, L"Animation speed: " + std::to_wstring(spd) + L"%.");
            }
        }
    } else if (slider_id == ID_SLIDER_PL1 || slider_id == ID_SLIDER_PL2 ||
               slider_id == ID_SLIDER_PL4 || slider_id == ID_SLIDER_ICC) {
        uint16_t psu = st.ui.caps.design.shipping_adapter_watts;
        bool two_b = st.ui.caps.design.two_byte_power_limit_supported;
        uint16_t max_pl1 = (psu >= 100) ? std::min<uint16_t>(200, static_cast<uint16_t>(psu - 30)) : 160;
        uint16_t max_pl2 = (psu >= 100) ? std::min<uint16_t>(240, psu) : 200;
        uint16_t max_pl4 = two_b ? 300 : 254;
        if (slider_id == ID_SLIDER_PL1) {
            st.cfg.bios_power.pl1_watts = static_cast<uint16_t>(std::lround(15.0f + t * static_cast<float>(max_pl1 - 15)));
            if (st.cfg.bios_power.pl2_watts < st.cfg.bios_power.pl1_watts) st.cfg.bios_power.pl2_watts = st.cfg.bios_power.pl1_watts;
        } else if (slider_id == ID_SLIDER_PL2) {
            st.cfg.bios_power.pl2_watts = static_cast<uint16_t>(std::lround(25.0f + t * static_cast<float>(max_pl2 - 25)));
            if (st.cfg.bios_power.pl1_watts > st.cfg.bios_power.pl2_watts) st.cfg.bios_power.pl1_watts = st.cfg.bios_power.pl2_watts;
            if (st.cfg.bios_power.pl4_watts < st.cfg.bios_power.pl2_watts) st.cfg.bios_power.pl4_watts = st.cfg.bios_power.pl2_watts;
        } else if (slider_id == ID_SLIDER_PL4) {
            st.cfg.bios_power.pl4_watts = static_cast<uint16_t>(std::lround(60.0f + t * static_cast<float>(max_pl4 - 60)));
        } else {
            st.cfg.bios_power.icc_max_amps = static_cast<uint16_t>(std::lround(60.0f + t * 180.0f));
        }
        SanitizeBiosPowerLimits(st.cfg.bios_power, psu, two_b);
        RequestRepaint(st);
        if (commit_hw) PersistConfig(st);
    } else if (slider_id == ID_SLIDER_SURF_TEMP || slider_id == ID_SLIDER_BATT_DRAIN) {
        if (slider_id == ID_SLIDER_SURF_TEMP) {
            st.cfg.adaptive_power.unleashed_surface_temp_c =
                static_cast<uint8_t>(std::clamp<int>(static_cast<int>(std::lround(42.0f + t * 12.0f)), 42, 54));
        } else {
            int raw = static_cast<int>(std::lround(10.0f + t * 30.0f));
            raw = ((raw + 2) / 5) * 5;  // 5% steps matching HP 10..40% slider
            st.cfg.adaptive_power.max_battery_drain_pct = static_cast<uint8_t>(std::clamp(raw, 10, 40));
        }
        RequestRepaint(st);
        if (commit_hw) {
            PersistConfig(st);
            HwCmd c{};
            c.kind = HwCmdKind::UpdateAdaptivePowerConfig;
            c.adaptive_power = st.cfg.adaptive_power;
            EnqueueCmd(st, std::move(c), true);
        }
    } else if (slider_id == ID_SLIDER_MON_BRIGHT || slider_id == ID_SLIDER_MON_CONTRAST) {
        if (st.ui.external_monitors.empty()) return;
        int sel = std::clamp(st.selected_mon_idx, 0, static_cast<int>(st.ui.external_monitors.size()) - 1);
        uint8_t pct = static_cast<uint8_t>(std::round(t * 100.0f));
        if (slider_id == ID_SLIDER_MON_BRIGHT) {
            st.ui.external_monitors[static_cast<size_t>(sel)].brightness = pct;
        } else {
            st.ui.external_monitors[static_cast<size_t>(sel)].contrast = pct;
        }
        RequestRepaint(st);
        if (commit_hw) {
            HwCmd c{};
            c.kind = (slider_id == ID_SLIDER_MON_BRIGHT) ? HwCmdKind::SetMonitorBrightness : HwCmdKind::SetMonitorContrast;
            c.u32_val = static_cast<uint32_t>(sel);
            c.value = pct;
            EnqueueCmd(st, std::move(c), true);
        }
    } else if (slider_id == ID_SLIDER_GPU_CORE || slider_id == ID_SLIDER_GPU_MEM) {
        if (slider_id == ID_SLIDER_GPU_CORE) {
            int raw = static_cast<int>(std::lround(-200.0f + t * 450.0f));
            raw = ((raw + (raw >= 0 ? 2 : -2)) / 5) * 5;
            st.cfg.gpu_tuning.core_offset_mhz = std::clamp(raw, -200, 250);
        } else {
            int raw = static_cast<int>(std::lround(-500.0f + t * 1500.0f));
            raw = ((raw + (raw >= 0 ? 12 : -12)) / 25) * 25;
            st.cfg.gpu_tuning.mem_offset_mhz = std::clamp(raw, -500, 1000);
        }
        RequestRepaint(st);
        if (commit_hw) PersistConfig(st);
    }
}

void HandleClick(AppState& st, int id, float dip_x, float dip_y) {
    if (id == ID_NONE) return;

    if (id >= ID_NAV_DASHBOARD && id <= ID_NAV_ABOUT) {
        st.active_page = id - ID_NAV_DASHBOARD;
        st.ui_page.store(st.active_page, std::memory_order_relaxed);
        if (st.active_page == 5 && st.disp_subtab == 0 && !st.nvapi_auto_queried) {
            st.nvapi_auto_queried = true;
            EnqueueCmd(st, {HwCmdKind::RefreshNvApi}, true);
        }
        if (st.active_page == 6) {
            EnqueueCmd(st, {HwCmdKind::RefreshHubStatus}, true);
        }
        RequestRepaint(st);
        return;
    }
    if (id == ID_DASH_LIGHTING_CUSTOM) {
        st.active_page = 2;
        st.ui_page.store(2, std::memory_order_relaxed);
        RequestRepaint(st);
        return;
    }
    if (id == ID_BTN_DASH_HUD) {
        ToggleVitalsHud(st, !st.cfg.vitals_hud_enabled);
        return;
    }

    if (id == ID_BTN_ELEVATE) { RelaunchElevated(st); return; }
    if (id == ID_BTN_HIDE_TRAY) { HideToTray(st); return; }
    if (id == ID_BTN_REFRESH) {
        SetUiStatusLocal(st, L"Syncing hardware...");
        EnqueueCmd(st, {HwCmdKind::RefreshAll}, true);
        return;
    }

    if (id >= ID_PERF_SLOT_BASE && id < ID_PERF_SLOT_BASE + 4) {
        auto slots = GetProfileSlots(st.ui);
        DispatchProfile(st, slots[id - ID_PERF_SLOT_BASE].profile);
        return;
    }
    if (id == ID_BTN_PREVIEW_OSD) { TriggerFnPOsd(st); return; }
    if (id == ID_TOGGLE_SYNC_POWER) {
        st.cfg.sync_win_power = !st.cfg.sync_win_power;
        PersistConfig(st);
        SetUiStatusLocal(st, st.cfg.sync_win_power ? L"Windows Power Mode sync enabled."
                                                   : L"Windows Power Mode sync disabled.");
        return;
    }
    if (id == ID_FAN_AUTO) {
        st.cfg.fan_curve_enabled = false;
        st.ui.max_fan_on = false;
        st.ui.manual_fan_active = false;
        st.ui.fan_curve_active = false;
        PersistConfig(st);
        RequestRepaint(st);
        EnqueueCmd(st, {HwCmdKind::SetFanAuto});
        return;
    }
    if (id == ID_FAN_MAX) {
        st.cfg.fan_curve_enabled = false;
        st.ui.fan_curve_active = false;
        PersistConfig(st);
        EnqueueCmd(st, {HwCmdKind::ToggleMaxFan});
        return;
    }
    if (id == ID_FAN_CURVE) {
        DispatchFanCurveEnabled(st, !st.ui.fan_curve_active);
        return;
    }
    if (id >= ID_CURVE_PRESET_BASE && id < ID_CURVE_PRESET_BASE + 3) {
        auto preset = static_cast<FanCurvePreset>(id - ID_CURVE_PRESET_BASE);
        st.cfg.fan_curve_points = GetFanCurvePreset(preset);
        DispatchFanCurvePoints(st, true);
        SetUiStatusLocal(st, L"Fan curve preset loaded: " + std::wstring(FanCurvePresetName(preset)) + L".");
        return;
    }
    if (id >= ID_CURVE_PT_BASE && id < ID_CURVE_PT_BASE + static_cast<int>(kFanCurvePointCount)) {
        st.dragging_curve_idx = id - ID_CURVE_PT_BASE;
        SetCapture(st.hwnd);
        UpdateCurvePointFromPos(st, st.dragging_curve_idx, dip_x, dip_y, false);
        return;
    }
    if (id == ID_GPUPWR_MIN || id == ID_GPUPWR_MED || id == ID_GPUPWR_MAX) {
        HwCmd c{};
        c.kind = HwCmdKind::SetGpuPower;
        if (id == ID_GPUPWR_MIN) { c.gpu_power = {false, false, 1, 87}; c.text = L"Minimum (Base TGP)"; }
        else if (id == ID_GPUPWR_MED) { c.gpu_power = {true, false, 1, 87}; c.text = L"Medium (cTGP)"; }
        else { c.gpu_power = {true, true, 1, 87}; c.text = L"Maximum (cTGP + Dynamic Boost)"; }
        st.ui.gpu_power = c.gpu_power;
        RequestRepaint(st);
        EnqueueCmd(st, std::move(c));
        return;
    }
    if (id >= ID_HZ_BASE && id < ID_HZ_BASE + 8) {
        size_t idx = static_cast<size_t>(id - ID_HZ_BASE);
        if (idx < st.ui.disp_info.supported_hz.size()) {
            ApplyDisplayHzAction(st, st.ui.disp_info.supported_hz[idx]);
        }
        return;
    }

    if (id >= ID_KB_ZONE_BASE && id < ID_KB_ZONE_BASE + 4) {
        PickZoneColor(st, static_cast<size_t>(id - ID_KB_ZONE_BASE));
        return;
    }
    if (id >= ID_SWATCH_ZONE_BASE && id < ID_SWATCH_ZONE_BASE + 4) {
        PickZoneColor(st, static_cast<size_t>(id - ID_SWATCH_ZONE_BASE));
        return;
    }
    if (id == ID_TOGGLE_BACKLIGHT) {
        st.ui.backlight.enabled = !st.ui.backlight.enabled;
        PersistConfig(st);
        RequestRepaint(st);
        HwCmd c{};
        c.kind = HwCmdKind::SetBacklight;
        c.flag = st.ui.backlight.enabled;
        EnqueueCmd(st, std::move(c), true);
        return;
    }
    if (id == ID_TOGGLE_IDLE_BL) {
        st.cfg.backlight_idle_off = !st.cfg.backlight_idle_off;
        PersistConfig(st);
        RequestRepaint(st);
        HwCmd c{};
        c.kind = HwCmdKind::SetIdleBacklight;
        c.flag = st.cfg.backlight_idle_off;
        EnqueueCmd(st, std::move(c), true);
        return;
    }
    if (id >= ID_ANIM_BASE && id < ID_ANIM_BASE + 9) {
        DispatchAnimation(st, static_cast<RgbEffect>(id - ID_ANIM_BASE));
        return;
    }
    if (id == ID_BTN_REVERSE) {
        st.anim_cfg.reverse = !st.anim_cfg.reverse;
        PersistConfig(st);
        HwCmd c{};
        c.kind = HwCmdKind::UpdateAnimParams;
        c.value = st.anim_cfg.speed;
        c.flag = st.anim_cfg.reverse;
        EnqueueCmd(st, std::move(c), true);
        SetUiStatusLocal(st, st.anim_cfg.reverse ? L"Animation direction reversed." : L"Animation direction normal.");
        return;
    }
    if (id >= ID_PRESET_BASE && id < ID_PRESET_BASE + 6) {
        ApplyPresetAction(st, id - ID_PRESET_BASE);
        return;
    }

    if (id == ID_SLIDER_FAN || id == ID_SLIDER_BRIGHT || id == ID_SLIDER_SPEED ||
        id == ID_SLIDER_PL1 || id == ID_SLIDER_PL2 || id == ID_SLIDER_PL4 || id == ID_SLIDER_ICC ||
        id == ID_SLIDER_SURF_TEMP || id == ID_SLIDER_BATT_DRAIN ||
        id == ID_SLIDER_GPU_CORE || id == ID_SLIDER_GPU_MEM ||
        id == ID_SLIDER_MON_BRIGHT || id == ID_SLIDER_MON_CONTRAST) {
        st.dragging_slider_id = id;
        SetCapture(st.hwnd);
        UpdateSliderFromX(st, id, dip_x, false);
        return;
    }

    if (id == ID_PERF_SUBTAB_0 || id == ID_PERF_SUBTAB_1) {
        st.perf_subtab = (id == ID_PERF_SUBTAB_1) ? 1 : 0;
        RequestRepaint(st);
        return;
    }
    if (id == ID_BTN_PWR_APPLY) {
        PersistConfig(st);
        SetUiStatusLocal(st, L"Writing CPU power limits to BIOS...");
        HwCmd c{};
        c.kind = HwCmdKind::ApplyBiosPowerLimits;
        c.bios_power = st.cfg.bios_power;
        EnqueueCmd(st, std::move(c), true);
        return;
    }
    if (id == ID_BTN_PWR_RESET) {
        SetUiStatusLocal(st, L"Reloading stock BIOS power limits...");
        EnqueueCmd(st, {HwCmdKind::ResetBiosPowerLimits}, true);
        return;
    }
    if (id == ID_TOGGLE_ADAPTIVE_PWR) {
        st.cfg.adaptive_power.enabled = !st.cfg.adaptive_power.enabled;
        PersistConfig(st);
        RequestRepaint(st);
        HwCmd c{};
        c.kind = HwCmdKind::UpdateAdaptivePowerConfig;
        c.adaptive_power = st.cfg.adaptive_power;
        EnqueueCmd(st, std::move(c), true);
        return;
    }
    if (id == ID_BTN_LLC_DEC || id == ID_BTN_LLC_INC) {
        if (st.ui.bios_ready && st.ui.caps.load_line_supported) {
            int cur = (st.ui.caps.current_load_line > 0)
                          ? st.ui.caps.current_load_line : st.ui.caps.design.default_load_line;
            int next = std::clamp(cur + (id == ID_BTN_LLC_INC ? 1 : -1),
                                  1, static_cast<int>(st.ui.caps.design.load_line_levels));
            if (next != cur) {
                st.cfg.load_line_level = static_cast<uint8_t>(next);
                st.ui.caps.current_load_line = static_cast<uint8_t>(next);
                PersistConfig(st);
                RequestRepaint(st);
                HwCmd c{};
                c.kind = HwCmdKind::SetLoadLine;
                c.value = static_cast<uint8_t>(next);
                EnqueueCmd(st, std::move(c), true);
            }
        }
        return;
    }
    if (id == ID_TOGGLE_ECO_FPS_CAP) {
        st.cfg.gpu_tuning.eco_fps_cap_enabled = !st.cfg.gpu_tuning.eco_fps_cap_enabled;
        PersistConfig(st);
        RequestRepaint(st);
        HwCmd c{};
        c.kind = HwCmdKind::ToggleEcoFpsCap;
        c.flag = st.cfg.gpu_tuning.eco_fps_cap_enabled;
        EnqueueCmd(st, std::move(c), true);
        return;
    }
    if (id == ID_BTN_GPU_OC_APPLY || id == ID_BTN_GPU_OC_BOOST || id == ID_BTN_GPU_OC_RESET) {
        if (id == ID_BTN_GPU_OC_RESET) {
            st.cfg.gpu_tuning.core_offset_mhz = 0;
            st.cfg.gpu_tuning.mem_offset_mhz = 0;
        } else if (id == ID_BTN_GPU_OC_BOOST) {
            st.cfg.gpu_tuning.core_offset_mhz = 150;
            st.cfg.gpu_tuning.mem_offset_mhz = 200;
        }
        PersistConfig(st);
        RequestRepaint(st);
        SetUiStatusLocal(st, L"Applying NVIDIA GPU P0 clock offsets...");
        HwCmd c{};
        c.kind = HwCmdKind::ApplyGpuClocks;
        c.int_a = st.cfg.gpu_tuning.core_offset_mhz;
        c.int_b = st.cfg.gpu_tuning.mem_offset_mhz;
        EnqueueCmd(st, std::move(c), true);
        return;
    }
    if (id == ID_BTN_CLEANCREEK) {
        if (st.ui.clean_creek_running) {
            SetUiStatusLocal(st, L"Stopping CleanCreek...");
            EnqueueCmd(st, {HwCmdKind::StopCleanCreek}, true);
        } else {
            SetUiStatusLocal(st, L"Checking CleanCreek safety & starting...");
            EnqueueCmd(st, {HwCmdKind::StartCleanCreek}, true);
        }
        return;
    }

    if (id == ID_DISP_SUBTAB_0 || id == ID_DISP_SUBTAB_1) {
        st.disp_subtab = (id == ID_DISP_SUBTAB_1) ? 1 : 0;
        if (st.disp_subtab == 1 && !st.monitors_auto_scanned) {
            st.monitors_auto_scanned = true;
            EnqueueCmd(st, {HwCmdKind::ScanMonitors}, true);
        }
        RequestRepaint(st);
        return;
    }
    if (id == ID_BTN_MON_SCAN) {
        SetUiStatusLocal(st, L"Scanning for DDC/CI external monitors...");
        EnqueueCmd(st, {HwCmdKind::ScanMonitors}, true);
        return;
    }
    if (id >= ID_MON_SELECT_BASE && id < ID_MON_SELECT_BASE + 4) {
        st.selected_mon_idx = id - ID_MON_SELECT_BASE;
        RequestRepaint(st);
        return;
    }
    if (id >= ID_MON_PRESET_BASE && id < ID_MON_PRESET_BASE + 5 && !st.ui.external_monitors.empty()) {
        const uint8_t codes[5] = {0x01, 0x05, 0x06, 0x08, 0x0B};
        int idx = id - ID_MON_PRESET_BASE;
        int sel = std::clamp(st.selected_mon_idx, 0, static_cast<int>(st.ui.external_monitors.size()) - 1);
        HwCmd c{};
        c.kind = HwCmdKind::SetMonitorVcp;
        c.u32_val = static_cast<uint32_t>(sel);
        c.value = vcp::kColorPreset;
        c.vcp_val = codes[idx];
        c.text = L"Monitor color preset set to " + std::wstring(MonitorColorPresetName(codes[idx])) + L".";
        EnqueueCmd(st, std::move(c));
        return;
    }
    if (id >= ID_MON_INPUT_BASE && id < ID_MON_INPUT_BASE + 5 && !st.ui.external_monitors.empty()) {
        const uint8_t codes[5] = {0x0F, 0x10, 0x11, 0x12, 0x1B};
        int idx = id - ID_MON_INPUT_BASE;
        int sel = std::clamp(st.selected_mon_idx, 0, static_cast<int>(st.ui.external_monitors.size()) - 1);
        HwCmd c{};
        c.kind = HwCmdKind::SetMonitorVcp;
        c.u32_val = static_cast<uint32_t>(sel);
        c.value = vcp::kInputSource;
        c.vcp_val = codes[idx];
        c.text = L"Monitor input switched to " + std::wstring(MonitorInputName(codes[idx])) + L".";
        EnqueueCmd(st, std::move(c));
        return;
    }

    if (id == ID_GPU_HYBRID) { st.selected_gpu_mode = GpuMode::Hybrid; RequestRepaint(st); return; }
    if (id == ID_GPU_DISCRETE) { st.selected_gpu_mode = GpuMode::Discrete; RequestRepaint(st); return; }
    if (id == ID_GPU_OPTIMUS) { st.selected_gpu_mode = GpuMode::Optimus; RequestRepaint(st); return; }
    if (id == ID_GPU_UMA) { st.selected_gpu_mode = GpuMode::Uma; RequestRepaint(st); return; }
    if (id == ID_BTN_GPU_APPLY) { ApplyGpuModeAction(st); return; }

    if (id == ID_TOGGLE_AUTOSTART) {
        wchar_t exe_path[MAX_PATH]{};
        if (GetModuleFileNameW(nullptr, exe_path, MAX_PATH) > 0) {
            SetUiStatusLocal(st, L"Updating Windows logon startup task...");
            HwCmd c{};
            c.kind = HwCmdKind::ToggleAutoStart;
            c.flag = !st.ui.autostart_enabled;
            c.text = exe_path;
            EnqueueCmd(st, std::move(c));
        }
        return;
    }
    if (id == ID_TOGGLE_CLOSE_TRAY) {
        st.cfg.close_to_tray = !st.cfg.close_to_tray;
        PersistConfig(st);
        SetUiStatusLocal(st, st.cfg.close_to_tray ? L"Close button now minimizes to system tray."
                                                  : L"Close button now exits BadOmen.");
        return;
    }
    if (id == ID_TOGGLE_START_MIN) {
        st.cfg.start_minimized = !st.cfg.start_minimized;
        PersistConfig(st);
        SetUiStatusLocal(st, st.cfg.start_minimized ? L"BadOmen will start minimized in the tray."
                                                    : L"BadOmen will open its window on launch.");
        return;
    }
    if (id == ID_TOGGLE_TRANSLUCENT) {
        st.cfg.translucent_ui = !st.cfg.translucent_ui;
        PersistConfig(st);
        ApplyMainBackdrop(st);
        if (st.osd_hwnd) {
            st.osd_acrylic = ApplyWindowTranslucency(st.osd_hwnd, st.cfg.translucent_ui, 220);
            st.osd_canvas.DiscardTarget();
        }
        SetUiStatusLocal(st, st.cfg.translucent_ui ? L"Semi-transparent Acrylic UI enabled."
                                                   : L"Opaque dark UI enabled.");
        return;
    }
    if (id == ID_TOGGLE_DISABLE_HUB) {
        bool disable = !st.ui.hub_status.IsEffectivelyDisabled();
        SetUiStatusLocal(st, disable ? L"Disabling official OMEN Gaming Hub background..."
                                     : L"Restoring official OMEN Gaming Hub background...");
        HwCmd c{};
        c.kind = HwCmdKind::ToggleOfficialHub;
        c.flag = disable;
        EnqueueCmd(st, std::move(c));
        return;
    }
    if (id == ID_BTN_HUB_RECHECK) {
        SetUiStatusLocal(st, L"Checking official OMEN Gaming Hub status...");
        EnqueueCmd(st, {HwCmdKind::RefreshHubStatus}, true);
        return;
    }
    if (id == ID_BTN_QUIT_APP) { QuitApp(st); return; }

    // Smart Automation & Floating Vitals HUD actions
    if (id == ID_TOGGLE_AUTO_HZ) {
        st.cfg.automation.auto_hz_on_battery = !st.cfg.automation.auto_hz_on_battery;
        DispatchAutomationConfig(st);
        SetUiStatusLocal(st, st.cfg.automation.auto_hz_on_battery
                                 ? L"Auto display refresh rate on Battery/AC enabled."
                                 : L"Auto display refresh rate disabled.");
        return;
    }
    if (id == ID_TOGGLE_AUTO_ECO) {
        st.cfg.automation.auto_eco_on_battery = !st.cfg.automation.auto_eco_on_battery;
        DispatchAutomationConfig(st);
        SetUiStatusLocal(st, st.cfg.automation.auto_eco_on_battery
                                 ? L"Auto-Eco on Battery enabled."
                                 : L"Auto-Eco on Battery disabled.");
        return;
    }
    if (id == ID_TOGGLE_GAME_BOOST) {
        st.cfg.automation.game_boost_enabled = !st.cfg.automation.game_boost_enabled;
        DispatchAutomationConfig(st);
        SetUiStatusLocal(st, st.cfg.automation.game_boost_enabled
                                 ? L"Game Auto-Boost enabled."
                                 : L"Game Auto-Boost disabled.");
        return;
    }
    if (id == ID_BOOST_PERF || id == ID_BOOST_UNLEASHED) {
        st.cfg.automation.game_boost_profile =
            (id == ID_BOOST_UNLEASHED) ? ThermalProfile::Unleashed : ThermalProfile::Performance;
        DispatchAutomationConfig(st);
        SetUiStatusLocal(st, L"Game Auto-Boost target: " +
                                 std::wstring(ThermalProfileName(st.cfg.automation.game_boost_profile)) + L".");
        return;
    }
    if (id == ID_BTN_ADD_GAME_EXE) {
        PickAndAddGameExe(st);
        return;
    }
    if (id == ID_BTN_RESET_GAME_EXES) {
        AutomationConfig def_cfg{};
        st.cfg.automation.game_boost_exes = def_cfg.game_boost_exes;
        DispatchAutomationConfig(st);
        SetUiStatusLocal(st, L"Game Auto-Boost watch list reset to defaults.");
        return;
    }
    if (id == ID_TOGGLE_VITALS_HUD) {
        ToggleVitalsHud(st, !st.cfg.vitals_hud_enabled);
        return;
    }
    if (id >= ID_HUD_CORNER_BASE && id < ID_HUD_CORNER_BASE + 4) {
        st.cfg.vitals_hud_corner = static_cast<uint8_t>(id - ID_HUD_CORNER_BASE);
        PersistConfig(st);
        if (st.cfg.vitals_hud_enabled) UpdateVitalsHud(st);
        RequestRepaint(st);
        SetUiStatusLocal(st, L"Floating Vitals HUD position updated.");
        return;
    }

    // About tab actions: 5-click version easter egg & external links
    if (id == ID_ABOUT_VERSION) {
        ++st.about_ver_clicks;
        if (st.about_ver_clicks >= kEasterEggClicksRequired) {
            st.about_ver_clicks = 0;
            MessageBoxW(st.hwnd, kEasterEggMessage, kEasterEggTitle, MB_OK | MB_ICONINFORMATION);
        }
        return;
    }
    auto open_url = [&](const wchar_t* url, const wchar_t* label) {
        ShellExecuteW(st.hwnd, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
        SetUiStatusLocal(st, std::wstring(L"Opened ") + label + L".");
    };
    if (id == ID_ABOUT_WEBSITE)  { open_url(kAuthorWebsite, L"codefl0w.xyz"); return; }
    if (id == ID_ABOUT_DONATE)   { open_url(kDonateUrl, L"Buy Me a Coffee"); return; }
    if (id == ID_ABOUT_GITHUB)   { open_url(L"https://github.com/codefl0w", L"GitHub"); return; }
    if (id == ID_ABOUT_TWITTER)  { open_url(L"https://x.com/codefl0w_", L"X / Twitter"); return; }
    if (id == ID_ABOUT_TELEGRAM) { open_url(L"https://t.me/codefl0w", L"Telegram"); return; }
    if (id == ID_ABOUT_EMAIL)    { open_url(L"mailto:fl0w_dev@protonmail.com", L"Proton Mail"); return; }
}

void SyncSnapshotToUi(AppState& st) {
    uint8_t saved_fan_pct = st.ui.manual_fan_pct;
    uint8_t saved_bright = st.ui.backlight.brightness;
    int mon_sel = st.selected_mon_idx;
    uint32_t saved_mon_b = 0;
    uint32_t saved_mon_c = 0;
    bool has_saved_mon = (mon_sel >= 0 && static_cast<size_t>(mon_sel) < st.ui.external_monitors.size());
    if (has_saved_mon) {
        saved_mon_b = st.ui.external_monitors[static_cast<size_t>(mon_sel)].brightness;
        saved_mon_c = st.ui.external_monitors[static_cast<size_t>(mon_sel)].contrast;
    }
    {
        std::lock_guard<std::mutex> lk(st.snap_mtx);
        CopySnapshot(st.ui, st.shared_snap);
        if (st.anim_cfg.effect == RgbEffect::Static) {
            st.displayed_colors = st.ui.zone_colors;
        }
    }
    if (st.ui.bios_ready && st.ui.effective_profile != ThermalProfile::Unknown) {
        st.cfg.thermal_profile = st.ui.effective_profile;
    }
    // Preserve live slider thumb position if user is actively dragging it
    if (st.dragging_slider_id == ID_SLIDER_FAN) st.ui.manual_fan_pct = saved_fan_pct;
    if (st.dragging_slider_id == ID_SLIDER_BRIGHT) st.ui.backlight.brightness = saved_bright;
    if (has_saved_mon && static_cast<size_t>(mon_sel) < st.ui.external_monitors.size()) {
        if (st.dragging_slider_id == ID_SLIDER_MON_BRIGHT) {
            st.ui.external_monitors[static_cast<size_t>(mon_sel)].brightness = saved_mon_b;
        }
        if (st.dragging_slider_id == ID_SLIDER_MON_CONTRAST) {
            st.ui.external_monitors[static_cast<size_t>(mon_sel)].contrast = saved_mon_c;
        }
    }
    if (!st.gpu_selection_initialized && st.ui.current_gpu_mode != GpuMode::Unknown) {
        st.selected_gpu_mode = st.ui.current_gpu_mode;
        st.gpu_selection_initialized = true;
    }
}

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<AppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    if (st && st->msg_taskbar_created != 0 && msg == st->msg_taskbar_created) {
        st->tray_registered = false;
        RegisterTrayIcon(*st);
        return 0;
    }

    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = reinterpret_cast<AppState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;
            st->dpi = GetDpiForWindow(hwnd);
            st->msg_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");

            BOOL dark = TRUE;
            DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
            DWORD round_pref = 2 /*DWMWCP_ROUND*/;
            DwmSetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &round_pref, sizeof(round_pref));
            ApplyMainBackdrop(*st);

            if (st->app_icon) {
                SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(st->app_icon));
                SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(st->app_icon));
            }

            RegisterTrayIcon(*st);

            // Launch dedicated non-blocking background workers (UI stays 100% responsive!).
            st->hw_thread = std::thread(HardwareWorkerMain, st);
            st->ev_thread = std::thread(BiosEventWorkerMain, st);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            if (st) RenderFrame(*st, hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_SIZE: {
            if (st) {
                bool vis = (wp != SIZE_MINIMIZED && IsWindowVisible(hwnd));
                st->ui_visible.store(vis, std::memory_order_relaxed);
                if (wp != SIZE_MINIMIZED) {
                    st->canvas.Resize(LOWORD(lp), HIWORD(lp));
                    RequestRepaint(*st);
                }
            }
            return 0;
        }

        case WM_SHOWWINDOW: {
            if (st) st->ui_visible.store(wp != FALSE, std::memory_order_relaxed);
            return DefWindowProcW(hwnd, msg, wp, lp);
        }

        case WM_GETMINMAXINFO: {
            if (st) {
                auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
                mmi->ptMinTrackSize.x = MulDiv(900, static_cast<int>(st->dpi), 96);
                mmi->ptMinTrackSize.y = MulDiv(600, static_cast<int>(st->dpi), 96);
            }
            return 0;
        }

        case WM_DPICHANGED: {
            if (st) {
                st->dpi = HIWORD(wp);
                auto* rc = reinterpret_cast<const RECT*>(lp);
                SetWindowPos(hwnd, nullptr, rc->left, rc->top,
                             rc->right - rc->left, rc->bottom - rc->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
                RequestRepaint(*st);
            }
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (st) {
                if (!st->tracking_mouse) {
                    TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                    TrackMouseEvent(&tme);
                    st->tracking_mouse = true;
                }
                float dx = static_cast<float>(GET_X_LPARAM(lp)) * 96.0f / static_cast<float>(st->dpi);
                float dy = static_cast<float>(GET_Y_LPARAM(lp)) * 96.0f / static_cast<float>(st->dpi);

                if (st->dragging_curve_idx >= 0) {
                    UpdateCurvePointFromPos(*st, st->dragging_curve_idx, dx, dy, false);
                } else if (st->dragging_slider_id != ID_NONE) {
                    UpdateSliderFromX(*st, st->dragging_slider_id, dx, false);
                } else {
                    int hit = st->canvas.HitTest(dx, dy);
                    if (hit != st->hovered_id) {
                        st->hovered_id = hit;
                        RequestRepaint(*st);
                    }
                }
            }
            return 0;
        }

        case WM_MOUSELEAVE: {
            if (st) {
                st->tracking_mouse = false;
                if (st->hovered_id != ID_NONE) {
                    st->hovered_id = ID_NONE;
                    RequestRepaint(*st);
                }
            }
            return 0;
        }

        case WM_SETCURSOR: {
            if (st && LOWORD(lp) == HTCLIENT) {
                bool interactive = (st->hovered_id != ID_NONE ||
                                    st->dragging_slider_id != ID_NONE ||
                                    st->dragging_curve_idx >= 0);
                SetCursor(LoadCursorW(nullptr, interactive ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        }

        case WM_LBUTTONDOWN: {
            if (st) {
                float dx = static_cast<float>(GET_X_LPARAM(lp)) * 96.0f / static_cast<float>(st->dpi);
                float dy = static_cast<float>(GET_Y_LPARAM(lp)) * 96.0f / static_cast<float>(st->dpi);
                int hit = st->canvas.HitTest(dx, dy);
                HandleClick(*st, hit, dx, dy);
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            if (st && st->dragging_curve_idx >= 0) {
                float dx = static_cast<float>(GET_X_LPARAM(lp)) * 96.0f / static_cast<float>(st->dpi);
                float dy = static_cast<float>(GET_Y_LPARAM(lp)) * 96.0f / static_cast<float>(st->dpi);
                int cidx = st->dragging_curve_idx;
                st->dragging_curve_idx = -1;
                ReleaseCapture();
                UpdateCurvePointFromPos(*st, cidx, dx, dy, true);
            } else if (st && st->dragging_slider_id != ID_NONE) {
                float dx = static_cast<float>(GET_X_LPARAM(lp)) * 96.0f / static_cast<float>(st->dpi);
                int sid = st->dragging_slider_id;
                st->dragging_slider_id = ID_NONE;
                ReleaseCapture();
                UpdateSliderFromX(*st, sid, dx, true);
            }
            return 0;
        }

        case WM_CAPTURECHANGED: {
            if (st && (st->dragging_slider_id != ID_NONE || st->dragging_curve_idx >= 0)) {
                st->dragging_slider_id = ID_NONE;
                st->dragging_curve_idx = -1;
                RequestRepaint(*st);
            }
            return 0;
        }

        case WM_POWERBROADCAST: {
            if (st) {
                if (wp == PBT_APMPOWERSTATUSCHANGE) {
                    EnqueueCmd(*st, {HwCmdKind::PowerSourceChanged}, true);
                } else if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
                    EnqueueCmd(*st, {HwCmdKind::SystemResumed}, true);
                }
            }
            return TRUE;
        }

        case WM_DISPLAYCHANGE: {
            if (st) {
                EnqueueCmd(*st, {HwCmdKind::DisplayChanged}, true);
                if (st->cfg.vitals_hud_enabled) UpdateVitalsHud(*st);
            }
            return 0;
        }

        case WM_KEYDOWN: {
            if (st && wp == VK_ESCAPE) {
                if (st->osd_visible) {
                    CloseOsd(*st);
                } else if (st->cfg.close_to_tray) {
                    HideToTray(*st);
                }
                return 0;
            }
            break;
        }

        case WM_TIMER: {
            if (st && wp == kTimerOsdTick) StepOsdTimer(*st);
            return 0;
        }

        case WM_APP_HW_UPDATE: {
            if (st) {
                SyncSnapshotToUi(*st);
                UpdateTrayTooltip(*st);
                if (st->cfg.vitals_hud_enabled) UpdateVitalsHud(*st);
                RequestRepaint(*st);
            }
            return 0;
        }

        case WM_APP_ANIM_FRAME: {
            if (st) {
                {
                    std::lock_guard<std::mutex> lk(st->snap_mtx);
                    st->displayed_colors = st->shared_anim_frame;
                }
                if (st->active_page == 0 || st->active_page == 2) {
                    RequestRepaint(*st);
                }
            }
            return 0;
        }

        case WM_APP_BIOS_EVENT: {
            if (st) {
                uint32_t eid = static_cast<uint32_t>(wp);
                uint32_t edata = static_cast<uint32_t>(lp);
                if (eid == bios_event::kEventHotkey && edata == bios_event::kDataOmenKey) {
                    if (IsWindowVisible(hwnd) && !IsIconic(hwnd) && GetForegroundWindow() == hwnd) {
                        HideToTray(*st);
                    } else {
                        ShowFromTray(*st);
                        SetUiStatusLocal(*st, L"OMEN Key pressed.");
                    }
                } else if (eid == bios_event::kEventPerfHotkeyFnP && edata == bios_event::kDataPerfHotkeyFnP) {
                    TriggerFnPOsd(*st);
                } else if (eid == bios_event::kEventBacklightFnF4) {
                    EnqueueCmd(*st, {HwCmdKind::RefreshBacklight}, true);
                }
            }
            return 0;
        }

        case WM_APP_GPU_RESULT: {
            if (st) {
                bool ok = false;
                std::wstring err;
                {
                    std::lock_guard<std::mutex> lk(st->snap_mtx);
                    ok = st->gpu_result_ok;
                    err = st->gpu_result_msg;
                    CopySnapshot(st->ui, st->shared_snap);
                }
                RequestRepaint(*st);
                if (!ok) {
                    MessageBoxW(hwnd, err.c_str(), L"GPU Switch Failed", MB_OK | MB_ICONERROR);
                } else if (MessageBoxW(hwnd, L"BIOS GPU mode updated.\n\nReboot now to apply?",
                                       L"Reboot Required", MB_YESNO | MB_ICONINFORMATION) == IDYES) {
                    HANDLE token = nullptr;
                    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
                        TOKEN_PRIVILEGES tp{};
                        if (LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid)) {
                            tp.PrivilegeCount = 1;
                            tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
                            AdjustTokenPrivileges(token, FALSE, &tp, 0, nullptr, nullptr);
                        }
                        CloseHandle(token);
                    }
                    ExitWindowsEx(EWX_REBOOT | EWX_FORCEIFHUNG,
                                  SHTDN_REASON_MAJOR_HARDWARE | SHTDN_REASON_MINOR_RECONFIG);
                }
            }
            return 0;
        }

        case WM_TRAYICON: {
            if (st) {
                if (lp == WM_LBUTTONUP) {
                    if (IsWindowVisible(hwnd) && !IsIconic(hwnd) && GetForegroundWindow() == hwnd) {
                        HideToTray(*st);
                    } else {
                        ShowFromTray(*st);
                    }
                } else if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) {
                    ShowTrayContextMenu(*st);
                }
            }
            return 0;
        }

        case WM_APP_RESTORE: {
            if (st) ShowFromTray(*st);
            return 0;
        }

        case WM_APP_FNP_OSD: {
            if (st) TriggerFnPOsd(*st);
            return 0;
        }

        case WM_APP_TOGGLE_HUD: {
            if (st) ToggleVitalsHud(*st, !st->cfg.vitals_hud_enabled);
            return 0;
        }

        case WM_CLOSE: {
            if (st && st->cfg.close_to_tray && !st->really_quitting) {
                HideToTray(*st);
                return 0;
            }
            if (st) QuitApp(*st);
            else DestroyWindow(hwnd);
            return 0;
        }

        case WM_QUERYENDSESSION:
            return TRUE;

        case WM_ENDSESSION: {
            if (st && wp) {
                PersistConfig(*st);
                StopWorkers(*st);
                UnregisterTrayIcon(*st);
            }
            return 0;
        }

        case WM_DESTROY: {
            if (st) {
                CloseOsd(*st);
                HideHud(*st);
                if (st->osd_hwnd) {
                    DestroyWindow(st->osd_hwnd);
                    st->osd_hwnd = nullptr;
                }
                if (st->hud_hwnd) {
                    DestroyWindow(st->hud_hwnd);
                    st->hud_hwnd = nullptr;
                }
                UnregisterTrayIcon(*st);
                st->canvas.DiscardTarget();
            }
            PostQuitMessage(0);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, PWSTR cmdline, int show_cmd) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    std::wstring args = cmdline ? cmdline : L"";
    bool start_tray = (args.find(L"--tray") != std::wstring::npos ||
                       args.find(L"--minimized") != std::wstring::npos);
    bool replace_mode = (args.find(L"--replace") != std::wstring::npos);

    HANDLE mutex = CreateMutexW(nullptr, FALSE, kMutexName);
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (replace_mode) {
            for (int i = 0; i < 15; ++i) {
                CloseHandle(mutex);
                Sleep(100);
                mutex = CreateMutexW(nullptr, FALSE, kMutexName);
                if (mutex && GetLastError() != ERROR_ALREADY_EXISTS) break;
            }
        } else {
            HWND existing = FindWindowW(kWindowClass, nullptr);
            if (existing) PostMessageW(existing, WM_APP_RESTORE, 0, 0);
            CloseHandle(mutex);
            return 0;
        }
    }

    auto state = std::make_unique<AppState>();
    state->hinst = hinst;
    state->instance_mutex = mutex;
    state->start_in_tray = start_tray;
    state->config_loaded = LoadAppConfig(state->cfg);
    state->ui.zone_colors = state->cfg.zone_colors;
    state->displayed_colors = state->cfg.zone_colors;
    state->ui.backlight.enabled = state->cfg.backlight_on;
    state->ui.backlight.brightness = state->cfg.backlight_brightness;
    state->anim_cfg.effect = state->config_loaded ? state->cfg.rgb_effect : RgbEffect::Static;
    state->anim_cfg.speed = state->cfg.rgb_speed;
    state->anim_cfg.reverse = state->cfg.rgb_reverse;
    state->app_icon = static_cast<HICON>(LoadImageW(hinst, MAKEINTRESOURCEW(101), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR));
    if (!state->app_icon) state->app_icon = CreateBadOmenTrayIcon();

    if (!state->canvas.Initialize()) {
        MessageBoxW(nullptr, L"Failed to initialize GDI+ UI renderer.", L"BadOmen", MB_ICONERROR);
        if (state->app_icon) DestroyIcon(state->app_icon);
        if (state->instance_mutex) CloseHandle(state->instance_mutex);
        return 1;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = state->app_icon;
    wc.hIconSm = state->app_icon;
    wc.lpszClassName = kWindowClass;
    RegisterClassExW(&wc);

    WNDCLASSEXW owc{};
    owc.cbSize = sizeof(owc);
    owc.style = CS_DROPSHADOW;
    owc.lpfnWndProc = OsdWndProc;
    owc.hInstance = hinst;
    owc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    owc.lpszClassName = kOsdWindowClass;
    RegisterClassExW(&owc);

    WNDCLASSEXW hwc{};
    hwc.cbSize = sizeof(hwc);
    hwc.lpfnWndProc = HudWndProc;
    hwc.hInstance = hinst;
    hwc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    hwc.lpszClassName = kHudWindowClass;
    RegisterClassExW(&hwc);

    UINT sys_dpi = GetDpiForSystem();
    RECT wr{0, 0, MulDiv(960, static_cast<int>(sys_dpi), 96), MulDiv(616, static_cast<int>(sys_dpi), 96)};
    DWORD style = WS_OVERLAPPEDWINDOW;
    AdjustWindowRectExForDpi(&wr, style, FALSE, 0, sys_dpi);

    HWND hwnd = CreateWindowExW(
        0, kWindowClass, L"BadOmen",
        style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        wr.right - wr.left, wr.bottom - wr.top,
        nullptr, nullptr, hinst, state.get());
    if (!hwnd) {
        if (state->app_icon) DestroyIcon(state->app_icon);
        if (state->instance_mutex) CloseHandle(state->instance_mutex);
        return 1;
    }

    state->hud_enabled.store(state->cfg.vitals_hud_enabled, std::memory_order_relaxed);
    if (state->cfg.vitals_hud_enabled) {
        UpdateVitalsHud(*state);
    }

    bool hide_on_start = start_tray || state->cfg.start_minimized;
    state->ui_visible.store(!hide_on_start, std::memory_order_relaxed);
    if (!hide_on_start) {
        ShowWindow(hwnd, show_cmd);
        UpdateWindow(hwnd);
    } else {
        SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    StopWorkers(*state);
    if (state->app_icon) DestroyIcon(state->app_icon);
    if (state->instance_mutex) CloseHandle(state->instance_mutex);
    return static_cast<int>(msg.wParam);
}
