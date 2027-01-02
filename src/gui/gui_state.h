#pragma once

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
#include "optimizer.h"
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

namespace badomen::gui {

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

    // Sidebar (9 pages)
    ID_NAV_DASHBOARD = 100,
    ID_NAV_PERF = 101,
    ID_NAV_LIGHTING = 102,
    ID_NAV_AUTOMATION = 103,
    ID_NAV_DEVICE = 104,
    ID_NAV_GPU = 105,
    ID_NAV_OPTIMIZER = 106,
    ID_NAV_SETTINGS = 107,
    ID_NAV_ABOUT = 108,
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
    ID_CURVE_SLOT_BASE = 215,   // 215..218 (4 named custom curve profile slots)
    ID_GPUPWR_MIN = 220,
    ID_GPUPWR_MED = 221,
    ID_GPUPWR_MAX = 222,
    ID_HZ_BASE = 230,          // 230..237
    ID_CURVE_PT_BASE = 240,    // 240..244 (5 draggable points)
    ID_CURVE_IMPORT = 246,
    ID_CURVE_EXPORT = 247,
    ID_CURVE_RESET = 248,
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

    // Native System Optimizer
    ID_OPT_BOOST_RAM = 520,
    ID_OPT_SCAN = 521,
    ID_OPT_CLEAN = 522,
    ID_OPT_CAT_BASE = 530,  // 530..536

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
    IDM_TRAY_FAN_SLOT_BASE = 5023,   // 5023..5026
    IDM_TRAY_RGB_BL_OFF = 5029,
    IDM_TRAY_RGB_ANIM_BASE = 5030,   // 5030..5038
    IDM_TRAY_HZ_BASE = 5050,         // 5050..5059
    IDM_TRAY_AUTOSTART = 5080,
    IDM_TRAY_ELEVATE = 5081,
    IDM_TRAY_QUIT = 5099,
};

enum class HwCmdKind {
    RefreshAll,
    WakeTelemetry,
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
    OptimizerScan,
    OptimizerClean,
    OptimizerBoostRam,
};

struct HwCmd {
    HwCmdKind kind = HwCmdKind::RefreshAll;
    uint64_t seq = 0;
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

inline int ActiveIrTempC(const OmenCapabilities& caps, const BiosSensors& sensors) {
    return caps.design.use_board_sensor_as_ir ? sensors.ambient_temp_c : sensors.ir_temp_c;
}

inline bool CanSoftwareFanControl(const OmenCapabilities& caps) {
    return caps.fan_table.valid() || caps.desktop_sw_fan_supported;
}

// Thread-safe snapshot published from HardwareWorker to the UI thread.
// Large, rarely-changing inventory structs are held via shared_ptr<const T>
// so periodic snapshot copies avoid repeated heap allocations and fragmentation.
struct SharedSnapshot {
    bool bios_ready = false;
    std::shared_ptr<const SystemInfo> sys_info = std::make_shared<const SystemInfo>();
    std::shared_ptr<const OmenCapabilities> caps = std::make_shared<const OmenCapabilities>();
    SystemTelemetry tel{};
    BiosSensors bios_sensors{};
    PowerDiagnostics power_diag{};
    std::vector<uint32_t> fan_rpms;
    DisplayModeInfo disp_info{};
    WinPowerOverlay win_power = WinPowerOverlay::Unknown;
    bool autostart_enabled = false;
    std::shared_ptr<const OfficialHubStatus> hub_status = std::make_shared<const OfficialHubStatus>();
    uint8_t current_load_line = 0;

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
    uint64_t applied_profile_seq = 0;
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
    uint32_t nvapi_saved_pre_eco_fps = 0;
    NvGpuClockInfo nvapi_clocks{};

    bool opt_busy = false;
    bool opt_has_scan = false;
    std::shared_ptr<const OptimizerScanSummary> opt_scan = std::make_shared<const OptimizerScanSummary>();
    bool opt_has_clean = false;
    std::shared_ptr<const OptimizerCleanSummary> opt_clean = std::make_shared<const OptimizerCleanSummary>();
    bool opt_has_ram = false;
    RamBoostResult opt_ram{};

    FourZoneColors zone_colors{};
    BacklightState backlight{true, 100, 0xE4};
    RgbEffect active_anim_effect = RgbEffect::Static;
    uint64_t applied_anim_seq = 0;
    int last_temp_c = 50;
    size_t hid_dev_count = 0;
    bool has_hid_lamp = false;

    std::wstring status_msg = L"Initializing hardware...";
    double working_set_mb = 0.0;
};

struct AppState {
    HINSTANCE hinst = nullptr;
    HWND hwnd = nullptr;
    HANDLE instance_mutex = nullptr;
    UINT dpi = 96;
    UINT msg_taskbar_created = 0;
    HICON app_icon = nullptr;
    HCURSOR cur_arrow = nullptr;
    HCURSOR cur_hand = nullptr;
    bool tray_registered = false;
    std::wstring last_tray_tip;
    bool really_quitting = false;
    bool start_in_tray = false;
    bool start_on_boot = false;

    // UI-only rendering & interaction state (never touched by worker threads)
    D2dCanvas canvas{};
    int active_page = 0;  // 0=Dashboard, 1=Performance, 2=Lighting, 3=Automation, 4=Device, 5=Displays/MUX, 6=Optimizer, 7=Settings, 8=About
    int perf_subtab = 0;  // 0=Profiles & Fans, 1=Power & CleanCreek
    int disp_subtab = 0;  // 0=GPU MUX, 1=External Monitors
    int selected_mon_idx = 0;
    bool monitors_auto_scanned = false;
    bool nvapi_auto_queried = false;
    bool opt_auto_scanned = false;
    int about_ver_clicks = 0;
    int hovered_id = ID_NONE;
    int dragging_slider_id = ID_NONE;
    int dragging_curve_idx = -1;
    UiRect curve_plot_rect{};
    bool tracking_mouse = false;
    bool main_acrylic = false;
    ULONGLONG last_ws_read_ms = 0;
    COLORREF custom_colors[16]{};

    // Floating Fn+P OSD state (UI thread only)
    HWND osd_hwnd = nullptr;
    UINT osd_dpi = 96;
    D2dCanvas osd_canvas{};
    bool osd_canvas_ready = false;
    bool osd_acrylic = false;
    bool osd_visible = false;
    bool osd_dirty = false;
    bool osd_tracking_mouse = false;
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
    std::atomic<HWND> post_hwnd{nullptr};
    std::atomic<uint64_t> profile_req_seq{0};
    std::atomic<uint64_t> anim_req_seq{0};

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


// Formatting, config & command helpers (gui_actions.cpp)
std::array<ProfileSlot, 4> GetProfileSlots(const SharedSnapshot& s);
ThermalProfile DisplayedProfile(const AppState& st);
std::wstring FormatFloat1(double v);
std::wstring FormatUptime();
double ReadWorkingSetMb();
void RequestRepaint(AppState& st);
void PersistConfig(AppState& st);
void SyncSnapshotFromWorker(AppState& st);
void EnqueueCmd(AppState& st, HwCmd cmd, bool coalesce_same_kind = false);
void SetUiStatusLocal(AppState& st, const std::wstring& msg);

// UI command dispatchers & dialogs (gui_actions.cpp)
void DispatchProfile(AppState& st, ThermalProfile prof);
void DispatchAnimation(AppState& st, RgbEffect eff);
void DispatchStaticPalette(AppState& st, bool stop_anim);
void ApplyDisplayHzAction(AppState& st, uint32_t hz);
void DispatchAutomationConfig(AppState& st);
void DispatchFanCurveEnabled(AppState& st, bool enable);
void DispatchFanCurvePoints(AppState& st, bool persist);
void SelectFanCurveSlot(AppState& st, uint8_t slot_idx, bool activate_custom = false);
void ResetFanCurveSlotAction(AppState& st);
void ImportFanCurveAction(AppState& st);
void ExportFanCurveAction(AppState& st);
void PickAndAddGameExe(AppState& st);
void PickZoneColor(AppState& st, size_t zone_idx);
void ApplyPresetAction(AppState& st, int idx);
void ApplyGpuModeAction(AppState& st);
void ApplyMainBackdrop(AppState& st);
void RelaunchElevated(AppState& st);

// Pointer, slider & click handlers (gui_actions.cpp)
void UpdateCurvePointFromPos(AppState& st, int idx, float dip_x, float dip_y, bool commit);
void UpdateSliderFromX(AppState& st, int slider_id, float dip_x, bool commit_hw);
void HandleClick(AppState& st, int id, float dip_x, float dip_y);

// Tray icon, Fn+P Acrylic OSD & Floating Vitals HUD (gui_overlays.cpp)
void UpdateTrayTooltip(AppState& st);
void RegisterTrayIcon(AppState& st);
void UnregisterTrayIcon(AppState& st);
void HideToTray(AppState& st);
void ShowFromTray(AppState& st);
void ShowTrayContextMenu(AppState& st);
void RenderOsdFrame(AppState& st, HDC paint_dc);
void CloseOsd(AppState& st);
void CommitAndCloseOsd(AppState& st, int slot_idx);
LRESULT CALLBACK OsdWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
void EnsureOsdWindow(AppState& st);
void TriggerFnPOsd(AppState& st);
void StepOsdTimer(AppState& st);
LRESULT CALLBACK HudWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
void EnsureHudWindow(AppState& st);
void HideHud(AppState& st);
void UpdateVitalsHud(AppState& st);
void ToggleVitalsHud(AppState& st, bool enable);

// Page renderers (gui_pages_core.cpp & gui_pages_sys.cpp)
void RenderSidebar(AppState& st, float H);
void RenderPageDashboard(AppState& st, float x0, float x1);
void RenderPagePerformance(AppState& st, float x0, float x1);
void RenderPagePerfPower(AppState& st, float x0, float x1);
void RenderPageLighting(AppState& st, float x0, float x1);
void RenderPageAutomation(AppState& st, float x0, float x1);
void RenderPageDevice(AppState& st, float x0, float x1);
void RenderPageGpuMux(AppState& st, float x0, float x1);
void RenderPageMonitors(AppState& st, float x0, float x1);
void RenderPageOptimizer(AppState& st, float x0, float x1);
void RenderPageSettings(AppState& st, float x0, float x1);
void RenderPageAbout(AppState& st, float x0, float x1);
void RenderFrame(AppState& st, HDC paint_dc);

// Background hardware & BIOS event workers (gui_worker.cpp)
void HardwareWorkerMain(
    AppState* st,
    AppConfig initial_cfg,
    bool config_loaded,
    bool start_in_tray,
    bool start_on_boot);
void BiosEventWorkerMain(AppState* st);

// Lifecycle helpers (gui_main.cpp)
void StopWorkers(AppState& st);
void QuitApp(AppState& st);

}  // namespace badomen::gui
