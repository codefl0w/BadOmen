// The fire within me burns eternal
// For what it lusts after
// Make me feel alive again
// Love again

#include "gui/gui_state.h"

namespace badomen::gui {

// ============================================================================
// Background Worker #1: Hardware I/O, Telemetry, Animations & Fan Keepalive
// ============================================================================

void HardwareWorkerMain(
    AppState* st,
    AppConfig initial_cfg,
    bool config_loaded,
    bool start_in_tray,
    bool start_on_boot) {
    ComScope com(COINIT_MULTITHREADED);

    HpWmiBios bios;
    CpuUsageSampler cpu_sampler;
    AcpiThermalMonitor acpi_thermal;
    NvmlMonitor nvml;
    std::vector<HidLightingDevice> hid_devs;
    int hid_lamp_idx = -1;

    SystemInfo local_sys_info{};
    OmenCapabilities local_caps{};
    OfficialHubStatus local_hub_status{};
    OptimizerScanSummary local_opt_scan{};
    OptimizerCleanSummary local_opt_clean{};

    SharedSnapshot local{};
    local.zone_colors = initial_cfg.zone_colors;
    local.backlight.enabled = initial_cfg.backlight_on;
    local.backlight.brightness = initial_cfg.backlight_brightness;
    bool idle_backlight_off = initial_cfg.backlight_idle_off;

    auto sync_sys_info = [&]() {
        local.sys_info = std::make_shared<const SystemInfo>(local_sys_info);
    };
    auto sync_caps = [&]() {
        local.caps = std::make_shared<const OmenCapabilities>(local_caps);
        local.current_load_line = local_caps.current_load_line;
    };
    auto sync_hub = [&]() {
        local.hub_status = std::make_shared<const OfficialHubStatus>(local_hub_status);
    };
    auto sync_opt_scan = [&]() {
        local.opt_scan = std::make_shared<const OptimizerScanSummary>(local_opt_scan);
    };
    auto sync_opt_clean = [&]() {
        local.opt_clean = std::make_shared<const OptimizerCleanSummary>(local_opt_clean);
    };

    RgbAnimConfig anim_cfg{};
    anim_cfg.effect = RgbEffect::Static;
    anim_cfg.speed = initial_cfg.rgb_speed;
    anim_cfg.reverse = initial_cfg.rgb_reverse;
    anim_cfg.base_colors = local.zone_colors;

    std::vector<uint8_t> cached_rgb_buf;
    FourZoneColors last_hw_frame{};
    bool has_last_hw_frame = false;
    std::vector<uint8_t> manual_fan_levels;
    ThermalProfile current_profile = initial_cfg.thermal_profile;
    bool sync_win_power = initial_cfg.sync_win_power;
    local.effective_profile = current_profile;
    uint64_t applied_profile_seq = 0;
    uint64_t applied_anim_seq = 0;

    // Custom fan curve & HP-style 3-sensor Profile Auto fan state
    FanCurvePoints curve_points = initial_cfg.fan_curve_points;
    SanitizeFanCurve(curve_points);
    FanCurveController curve_ctrl;
    SwFanController sw_fan_ctrl;
    std::vector<uint8_t> curve_last_lvls;

    // Battery / AC & Game Auto-Boost state
    AutomationConfig auto_cfg = initial_cfg.automation;
    std::vector<std::wstring> auto_exe_list = ParseExeWatchList(auto_cfg.game_boost_exes);
    AutomationEngine auto_engine;
    std::wstring cached_running_game;

    // Closed-loop AC Adaptive Power Governor state
    AdaptivePowerConfig adaptive_cfg = initial_cfg.adaptive_power;
    AdaptivePowerGovernor power_gov;
    bool manual_pl_override = false;
    uint16_t manual_pl1_watts = initial_cfg.bios_power.pl1_watts;

    // Lazy dynamic NVAPI controller (Eco 60 FPS cap + opt-in P0 GPU clock offsets)
    NvApiController nvapi;
    GpuTuningConfig gpu_tuning = initial_cfg.gpu_tuning;
    local.nvapi_eco_cap_active = gpu_tuning.eco_fps_cap_active;
    local.nvapi_saved_pre_eco_fps = gpu_tuning.saved_pre_eco_fps;

    auto persist_eco_fps_state = [&]() {
        SaveEcoFpsState(gpu_tuning.eco_fps_cap_active, gpu_tuning.saved_pre_eco_fps);
        local.nvapi_eco_cap_active = gpu_tuning.eco_fps_cap_active;
        local.nvapi_saved_pre_eco_fps = gpu_tuning.saved_pre_eco_fps;
    };

    auto sync_eco_fps_cap = [&](ThermalProfile prof) {
        if (!gpu_tuning.eco_fps_cap_enabled && !gpu_tuning.eco_fps_cap_active) return;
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
    bool boot_sweep_pending = false;
    bool boot_lighting_restored = false;
    clock::time_point boot_sweep_at{};

    struct TrayTipSig {
        int gpu_temp = -1;
        int ir_temp = -1;
        RgbEffect anim_eff = RgbEffect::Static;
        ThermalProfile prof = ThermalProfile::Unknown;
        bool operator==(const TrayTipSig&) const = default;
    };
    TrayTipSig last_tray_sig{};
    bool has_tray_sig = false;

    auto post_ui = [&](UINT msg, WPARAM wp = 0, LPARAM lp = 0) {
        if (st->stop_workers.load(std::memory_order_acquire)) return;
        HWND target = st->post_hwnd.load(std::memory_order_acquire);
        if (target) PostMessageW(target, msg, wp, lp);
    };

    auto publish = [&](bool force_ui_notify = true) {
        const bool vis = st->ui_visible.load(std::memory_order_relaxed);
        const bool hud_on = st->hud_enabled.load(std::memory_order_relaxed);

        local.effective_profile = current_profile;
        local.applied_profile_seq = applied_profile_seq;
        local.active_anim_effect = anim_cfg.effect;
        local.applied_anim_seq = applied_anim_seq;
        local.nvapi_eco_cap_active = gpu_tuning.eco_fps_cap_active;
        local.nvapi_saved_pre_eco_fps = gpu_tuning.saved_pre_eco_fps;
        local.auto_battery_eco_active = auto_engine.IsBatteryEcoActive();
        local.auto_game_boost_active = auto_engine.IsGameBoostActive();
        local.auto_active_game = auto_engine.ActiveGameExe();
        if (vis || hud_on) {
            local.working_set_mb = ReadWorkingSetMb();
        }
        {
            std::lock_guard<std::mutex> lk(st->snap_mtx);
            st->shared_snap = local;
        }

        TrayTipSig sig{};
        sig.gpu_temp = (local.tel.nv.available && local.tel.nv.temp_c > 0) ? local.tel.nv.temp_c : -1;
        sig.ir_temp = (sig.gpu_temp < 0) ? ActiveIrTempC(local_caps, local.bios_sensors) : -1;
        sig.anim_eff = (anim_cfg.effect != RgbEffect::Static && local.backlight.enabled)
                           ? anim_cfg.effect
                           : RgbEffect::Static;
        sig.prof = current_profile;
        const bool tip_changed = !has_tray_sig || !(sig == last_tray_sig);

        if (vis || hud_on || force_ui_notify || tip_changed) {
            last_tray_sig = sig;
            has_tray_sig = true;
            post_ui(WM_APP_HW_UPDATE);
        }
    };

    auto should_run_profile_auto_fans = [&](ThermalProfile prof) -> bool {
        return local.bios_ready &&
               local_caps.sw_fan_control_supported &&
               local_caps.fan_table.valid() &&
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
        int active_ir = ActiveIrTempC(local_caps, local.bios_sensors);
        auto sr = ResolveFanCurveSensor(
            local.tel.cpu_temp_c,
            local.tel.nv.available ? local.tel.nv.temp_c : -1,
            active_ir,
            local.bios_sensors.pch_temp_c,
            local.bios_sensors.vrm_temp_c);
        local.fan_curve_has_cpu = sr.has_cpu_temp;
        local.fan_curve_source = sr.source_label;

        const bool use_custom = local.bios_ready && local.fan_curve_active && CanSoftwareFanControl(local_caps);
        const bool use_profile = !use_custom && should_run_profile_auto_fans(current_profile);
        const bool was_profile = local.profile_fan_active;
        local.profile_fan_active = use_profile;

        if (!use_custom && !use_profile) {
            if (was_profile && local.bios_ready && !local.max_fan_on &&
                !local.manual_fan_active && !local.clean_creek_running) {
                OmenHardware hw(bios);
                std::wstring err;
                hw.SetFanAuto(current_profile, local_caps.design.thermal_policy_version, err);
                curve_ctrl.Reset();
                sw_fan_ctrl.Reset();
                curve_last_lvls.clear();
                local.fan_idle_mode = false;
                local.fan_target_rpm = 0;
            }
            return;
        }

        std::vector<uint8_t> lvls;
        bool write_desktop = false;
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
            if (local_caps.desktop_sw_fan_supported) {
                write_desktop = true;
                lvls.assign(7, 0xFFu);
                for (size_t i = 0; i < local_caps.fan_roles.size() && i < 7; ++i) {
                    if (local_caps.fan_roles[i] != FanRole::Unsupported &&
                        local_caps.fan_roles[i] != FanRole::Pump) {
                        lvls[i] = target_pct;
                    }
                }
                local.fan_target_rpm = 0;
            } else {
                lvls = (target_pct == 0) ? FanLevelsForCpuRpm(local_caps.fan_table, 0)
                                         : FanLevelsForPercent(local_caps.fan_table, target_pct);
                local.fan_target_rpm = lvls.empty() ? 0u : static_cast<uint32_t>(lvls[0]) * 100u;
            }
        } else {
            SwFanDecision dec = sw_fan_ctrl.Update(
                current_profile,
                local_caps.fan_table,
                local.tel.cpu_temp_c,
                local.tel.nv.available ? local.tel.nv.temp_c : -1,
                active_ir,
                force_write);
            local.fan_curve_temp_c = dec.ewma_cpu_c;
            local.fan_curve_target_pct = dec.target_pct;
            local.fan_target_rpm = static_cast<uint32_t>(dec.target_cpu_level) * 100u;
            local.fan_idle_mode = dec.idle_mode;
            local.fan_driver_sensor = dec.driver_sensor ? dec.driver_sensor : L"CPU";
            lvls = FanLevelsForCpuRpm(local_caps.fan_table, dec.target_cpu_level);
        }

        if (!lvls.empty() && (force_write || lvls != curve_last_lvls || clock::now() >= next_fan_keepalive)) {
            OmenHardware hw(bios);
            std::wstring err;
            bool ok = write_desktop ? hw.SetDesktopFanLevels(lvls, err)
                                    : hw.SetFanLevels(lvls, err);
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
        int active_ir = ActiveIrTempC(local_caps, local.bios_sensors);
        AdaptivePowerInputs in{};
        in.profile = current_profile;
        in.on_ac_power = local.tel.on_ac_power;
        in.low_wattage_adapter = local.power_diag.low_wattage_adapter;
        in.max_fan_on = local.max_fan_on;
        in.manual_pl_override = manual_pl_override;
        in.manual_pl1_watts = manual_pl1_watts;
        in.shipping_adapter_watts = local_caps.design.shipping_adapter_watts;
        in.live_adapter_watts = local.power_diag.has_adapter ? local.power_diag.adapter_watts : 0;
        in.two_byte_pl_supported = local_caps.design.two_byte_power_limit_supported;
        in.default_concurrent_tdp = local_caps.design.default_concurrent_tdp;
        in.is_intel = IsIntelCpuName(local_sys_info.cpu_name);
        in.default_pl4_watts = local_caps.design.default_pl4_watts;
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
                                 local_caps.design.two_byte_power_limit_supported, perr,
                                 in.is_intel);
        }
        if (act.write_gpu_power && local_caps.gpu_power_supported) {
            if (hw.SetGpuPower(act.gpu_power, perr)) {
                local.gpu_power = act.gpu_power;
                if (act.reassert_tpp_watts > 0) {
                    hw.SetConcurrentTdp(act.reassert_tpp_watts, perr);
                }
            }
        }
        if (act.write_pl4) {
            hw.SetCpuPl4(act.pl4_watts, local_caps.design.two_byte_power_limit_supported, perr);
        }
    };

    auto apply_profile = [&](ThermalProfile prof, bool do_win_sync) {
        if (!local.bios_ready) {
            local.status_msg = L"Run as Administrator to change BIOS thermal profile.";
            return;
        }
        OmenHardware hw(bios);
        std::wstring err;
        ThermalPolicyVersion ver = local_caps.design.thermal_policy_version;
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
        if (local_caps.gpu_power_supported) {
            GpuPowerState gp = GpuPowerForProfile(prof);
            std::wstring gerr;
            if (hw.SetGpuPower(gp, gerr)) local.gpu_power = gp;
        }

        // 2. Apply per-profile CPU PL1/PL2 & Concurrent TDP (TPP) via BIOS WMI
        //    (matches HP AdaptivePowerControlV1.ProcessModeChange + SetConcurrentTdp).
        {
            ProfilePowerTarget pt = ProfilePowerDefaults(
                prof, local_caps.design.shipping_adapter_watts,
                local_caps.design.two_byte_power_limit_supported,
                local_caps.design.default_concurrent_tdp);
            std::wstring perr;
            hw.SetCpuPowerLimits(pt.pl1_watts, pt.pl2_watts,
                                 local_caps.design.two_byte_power_limit_supported, perr,
                                 IsIntelCpuName(local_sys_info.cpu_name));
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
            if (local_caps.desktop_sw_fan_supported) {
                hw.SetDesktopFanLevels(manual_fan_levels, ferr);
            } else {
                hw.SetFanLevels(manual_fan_levels, ferr);
            }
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

    auto start_anim = [&](RgbEffect eff, bool force_backlight_on = true) {
        if (eff == RgbEffect::Static) {
            anim_cfg.effect = RgbEffect::Static;
            has_last_hw_frame = false;
            if (local.bios_ready && local_caps.wmi_rgb_zone_count > 0) {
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

        if (local.bios_ready && local_caps.wmi_rgb_zone_count > 0) {
            OmenHardware hw(bios);
            std::wstring err;
            if (cached_rgb_buf.size() < wmi_cmd::kFourZoneBufferSize) {
                hw.ReadRawFourZoneBuffer(cached_rgb_buf, err);
            }
            if (force_backlight_on && local_caps.wmi_backlight_supported && !local.backlight.enabled) {
                uint8_t lvl = local.backlight.brightness == 0 ? 100 : local.backlight.brightness;
                if (hw.SetBacklight(true, lvl, err)) {
                    local.backlight.enabled = true;
                    local.backlight.brightness = lvl;
                }
            }
        } else if (force_backlight_on && hid_lamp_idx >= 0 && !local.backlight.enabled) {
            local.backlight.enabled = true;
            if (local.backlight.brightness == 0) local.backlight.brightness = 100;
        }
        std::wstring msg = L"Animation active: " + std::wstring(RgbEffectName(eff));
        if (!local.bios_ready && hid_lamp_idx < 0) {
            msg += L" (preview only; elevate for BIOS hardware control)";
        }
        local.status_msg = msg;
    };

    // Applies the worker's current lighting state (never touches st->cfg from worker thread).
    auto apply_current_lighting = [&](bool allow_anim, RgbEffect target_effect) {
        anim_cfg.base_colors = local.zone_colors;
        std::wstring lerr;
        if (local.bios_ready) {
            OmenHardware hw(bios);
            hw.SetIdleBacklight(idle_backlight_off, lerr);
            if (local_caps.wmi_rgb_zone_count > 0 && target_effect == RgbEffect::Static) {
                hw.WriteFourZoneColorsCached(cached_rgb_buf, local.zone_colors, lerr);
            }
            if (local_caps.wmi_backlight_supported) {
                hw.SetBacklight(local.backlight.enabled, local.backlight.brightness, lerr);
            }
        } else if (hid_lamp_idx >= 0 && target_effect == RgbEffect::Static) {
            const RgbColor& c = local.zone_colors.zones[0];
            uint8_t pct = local.backlight.enabled ? local.backlight.brightness : 0u;
            uint8_t inten = static_cast<uint8_t>((pct * 255) / 100);
            SetLampArraySolidColor(hid_devs[hid_lamp_idx], c.r, c.g, c.b, inten, lerr);
        }

        if (allow_anim && target_effect != RgbEffect::Static) {
            start_anim(target_effect, false);
            next_anim = clock::now();
        } else if (target_effect == RgbEffect::Static) {
            anim_cfg.effect = RgbEffect::Static;
            has_last_hw_frame = false;
            std::lock_guard<std::mutex> lk(st->snap_mtx);
            st->shared_anim_frame = local.zone_colors;
        }
    };

    auto refresh_nvapi_now = [&]() {
        // Never wake a Hybrid/Optimus dGPU that is sleeping in D3.
        if (local.tel.nv.sleeping && !local.tel.nv.available) {
            local.nvapi_queried = true;
            return;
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
    };

    auto do_full_refresh = [&](bool is_initial) {
        std::wstring err;
        const bool boot_candidate = is_initial && (start_on_boot || start_in_tray);
        cached_rgb_buf.clear();

        // Enforce HP/OMEN hub disable BEFORE writing BIOS profiles or lighting on all elevated launches
        // so background HP services cannot overwrite our settings right after we write them.
        if (is_initial && IsOfficialHubDisabledInConfig() && IsProcessElevated()) {
            bool killed = false;
            std::wstring herr;
            EnforceOfficialOmenHubDisabled(killed, herr);
        }
        if (boot_candidate) {
            local.autostart_enabled = IsAutoStartTaskInstalled();
        }
        const bool apply_boot_lighting = boot_candidate && config_loaded;

        QuerySystemInfo(local_sys_info, err);
        sync_sys_info();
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
            hw.ProbeCapabilities(local_caps, local_sys_info.baseboard_product, local_sys_info.is_desktop);
            sync_caps();

            // Crash recovery: if a prior CleanCreek reverse-fan cycle was interrupted, clear it immediately.
            if (is_initial && GetCleanCreekDirtyFlag()) {
                if (local_caps.clean_creek_supported) {
                    hw.StopModernCleanCreek(local_caps.fan_count, local_caps.clean_creek_fan_mask,
                                            current_profile, local_caps.design.thermal_policy_version, err);
                }
                SetCleanCreekDirtyFlag(false);
            }

            bool no_reboot = false;
            hw.GetGpuMode(local.current_gpu_mode, no_reboot, err);
            hw.GetMaxFan(local.max_fan_on, err);
            hw.GetGpuPower(local.gpu_power, err);
            if (!apply_boot_lighting) {
                hw.GetBacklight(local.backlight, err);
                if (anim_cfg.effect == RgbEffect::Static) {
                    hw.GetFourZoneColors(local.zone_colors, err);
                }
            }
            hw.GetFanSpeeds(local.fan_rpms, err, local_caps.fan_count);
            local.bios_sensors = hw.GetBiosSensors();
            local.power_diag = hw.GetPowerDiagnostics();
        }

        local.tel = PollSystemTelemetry(cpu_sampler, nvml, &acpi_thermal);
        {
            int active_ir = ActiveIrTempC(local_caps, local.bios_sensors);
            auto sr = ResolveFanCurveSensor(
                local.tel.cpu_temp_c,
                local.tel.nv.available ? local.tel.nv.temp_c : -1,
                active_ir,
                local.bios_sensors.pch_temp_c,
                local.bios_sensors.vrm_temp_c);
            local.fan_curve_has_cpu = sr.has_cpu_temp;
            local.fan_curve_source = sr.source_label;
            if (sr.temp_c > 0) local.last_temp_c = sr.temp_c;
        }

        if (is_initial && config_loaded) {
            if (initial_cfg.fan_curve_enabled && local.bios_ready && CanSoftwareFanControl(local_caps)) {
                local.fan_curve_active = true;
                local.max_fan_on = false;
                local.manual_fan_active = false;
                curve_ctrl.Reset();
                curve_last_lvls.clear();
            }
            if (local.bios_ready &&
                (start_in_tray || start_on_boot || local.fan_curve_active || should_run_profile_auto_fans(current_profile))) {
                apply_profile(initial_cfg.thermal_profile, (start_in_tray || start_on_boot) ? initial_cfg.sync_win_power : false);
            }
            if (apply_boot_lighting) {
                local.zone_colors = initial_cfg.zone_colors;
                local.backlight.enabled = initial_cfg.backlight_on;
                local.backlight.brightness = initial_cfg.backlight_brightness;
                apply_current_lighting(true, initial_cfg.rgb_effect);
                boot_lighting_restored = true;
            } else if (initial_cfg.rgb_effect != RgbEffect::Static) {
                start_anim(initial_cfg.rgb_effect, false);
            }
            // Crash recovery: restore prior NVIDIA Max Frame Rate if app exited unexpectedly in Eco cap mode.
            if (gpu_tuning.eco_fps_cap_active &&
                (!gpu_tuning.eco_fps_cap_enabled || current_profile != ThermalProfile::Eco)) {
                sync_eco_fps_cap(current_profile);
            }
        }

        if (!is_initial) {
            if (local.nvapi_queried) refresh_nvapi_now();
            if (local.monitors_scanned) local.external_monitors = EnumerateExternalMonitors();
        }

        if (local.bios_ready) {
            local.status_msg = L"Connected to HP BIOS WMI (" +
                               std::wstring(ThermalPolicyVersionName(local_caps.design.thermal_policy_version)) + L").";
        } else {
            local.status_msg = L"Limited mode (click Elevate for BIOS fans, MUX & WMI RGB).";
        }
        {
            std::lock_guard<std::mutex> lk(st->snap_mtx);
            st->shared_anim_frame = local.zone_colors;
        }
        SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
        publish(true);

        // Defer slower task/service queries until after initial UI telemetry is live.
        if (!boot_candidate) {
            local.autostart_enabled = IsAutoStartTaskInstalled();
        }
        local_hub_status = QueryOfficialHubStatus();
        if (is_initial && IsOfficialHubDisabledInConfig() && IsProcessElevated() &&
            !local_hub_status.IsEffectivelyDisabled()) {
            bool killed = false;
            std::wstring herr;
            EnforceOfficialOmenHubDisabled(killed, herr);
            local_hub_status = QueryOfficialHubStatus();
        }
        sync_hub();
        if (boot_candidate && (local.autostart_enabled || IsOfficialHubDisabledInConfig() || boot_lighting_restored)) {
            boot_sweep_pending = true;
            boot_sweep_at = clock::now() + std::chrono::seconds(12);
        }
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
            hw.StopModernCleanCreek(local_caps.fan_count, local_caps.clean_creek_fan_mask,
                                    current_profile, local_caps.design.thermal_policy_version, err);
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

    bool init_acted = false;
    if (local.fan_curve_active || should_run_profile_auto_fans(current_profile)) {
        step_fan_curve(true);
        init_acted = true;
    }
    if (auto_cfg.auto_hz_on_battery || auto_cfg.auto_eco_on_battery) {
        if (run_automation(false)) init_acted = true;
    }
    if (init_acted) {
        publish(true);
    }

    while (!st->stop_workers.load(std::memory_order_acquire)) {
        // 1. Drain any pending UI commands immediately
        std::deque<HwCmd> batch;
        {
            std::unique_lock<std::mutex> lk(st->cmd_mtx);
            if (st->cmd_queue.empty()) {
                auto wake_at = next_telemetry;
                const bool anim_running = (anim_cfg.effect != RgbEffect::Static && local.backlight.enabled);
                if (anim_running && next_anim < wake_at) {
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
                if (boot_sweep_pending && boot_sweep_at < wake_at) {
                    wake_at = boot_sweep_at;
                }
                st->cmd_cv.wait_until(lk, wake_at, [&] {
                    return st->stop_workers.load(std::memory_order_relaxed) || !st->cmd_queue.empty();
                });
            }
            if (st->stop_workers.load(std::memory_order_acquire)) break;
            batch.swap(st->cmd_queue);
        }

        bool dirty_cmd = false;
        bool dirty_tel = false;
        for (const auto& cmd : batch) {
            std::wstring err;
            switch (cmd.kind) {
                case HwCmdKind::RefreshAll:
                    do_full_refresh(false);
                    break;

                case HwCmdKind::WakeTelemetry:
                    next_telemetry = clock::now();
                    break;

                case HwCmdKind::RefreshHubStatus:
                    local_hub_status = QueryOfficialHubStatus();
                    sync_hub();
                    local.autostart_enabled = IsAutoStartTaskInstalled();
                    dirty_cmd = true;
                    break;

                case HwCmdKind::RefreshBacklight:
                    if (local.bios_ready) {
                        OmenHardware hw(bios);
                        if (hw.GetBacklight(local.backlight, err)) {
                            SaveBacklightState(local.backlight.enabled, local.backlight.brightness);
                            if (local.backlight.enabled && anim_cfg.effect != RgbEffect::Static) {
                                has_last_hw_frame = false;
                                next_anim = clock::now();
                            }
                        }
                        dirty_cmd = true;
                    }
                    break;

                case HwCmdKind::ApplyProfile:
                    sync_win_power = cmd.flag;
                    auto_engine.NotifyUserProfile(cmd.profile, local.tel.on_ac_power);
                    apply_profile(cmd.profile, cmd.flag);
                    if (cmd.seq > applied_profile_seq) applied_profile_seq = cmd.seq;
                    dirty_cmd = true;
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
                            hw.EnterSoftwareFanControl(current_profile, local_caps.design.thermal_policy_version, err);
                            step_fan_curve(true);
                            local.status_msg = L"Fans set to Profile Auto (" +
                                               std::wstring(ThermalProfileName(current_profile)) + L" curve).";
                        } else if (hw.SetFanAuto(current_profile, local_caps.design.thermal_policy_version, err)) {
                            local.profile_fan_active = false;
                            local.status_msg = L"Fans restored to BIOS Auto curve.";
                        } else {
                            local.status_msg = L"Fan Auto failed: " + err;
                        }
                        dirty_cmd = true;
                    }
                    break;

                case HwCmdKind::ToggleMaxFan:
                    if (local.bios_ready && local_caps.max_fan_supported) {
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
                                hw.EnterSoftwareFanControl(current_profile, local_caps.design.thermal_policy_version, err);
                                sw_fan_ctrl.Reset();
                                step_fan_curve(true);
                            }
                            local.status_msg = target ? L"Max Fan mode enabled." : L"Max Fan mode disabled.";
                        } else {
                            local.status_msg = L"Max Fan failed: " + err;
                        }
                        dirty_cmd = true;
                    }
                    break;

                case HwCmdKind::SetManualFan:
                    if (local.bios_ready && CanSoftwareFanControl(local_caps)) {
                        local.fan_curve_active = false;
                        local.profile_fan_active = false;
                        curve_ctrl.Reset();
                        sw_fan_ctrl.Reset();
                        curve_last_lvls.clear();
                        local.manual_fan_pct = std::clamp<uint8_t>(cmd.value, 0, 100);
                        OmenHardware hw(bios);
                        if (local_caps.desktop_sw_fan_supported) {
                            std::vector<uint8_t> dt_lvls(7, 0xFFu);
                            for (size_t i = 0; i < local_caps.fan_roles.size() && i < 7; ++i) {
                                if (local_caps.fan_roles[i] != FanRole::Unsupported &&
                                    local_caps.fan_roles[i] != FanRole::Pump) {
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
                            dirty_cmd = true;
                            break;
                        }
                        hw.EnterSoftwareFanControl(current_profile, local_caps.design.thermal_policy_version, err);
                        auto lvls = FanLevelsForPercent(local_caps.fan_table, local.manual_fan_pct);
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
                        dirty_cmd = true;
                    }
                    break;

                case HwCmdKind::EnableFanCurve:
                    curve_points = cmd.curve_points;
                    SanitizeFanCurve(curve_points);
                    if (cmd.flag) {
                        if (local.bios_ready && CanSoftwareFanControl(local_caps)) {
                            OmenHardware hw(bios);
                            if (!local_caps.desktop_sw_fan_supported) {
                                hw.EnterSoftwareFanControl(current_profile, local_caps.design.thermal_policy_version, err);
                            }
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
                            local.status_msg = L"Elevate as Admin on a supported BIOS device to apply Custom Curve.";
                        }
                    } else {
                        local.fan_curve_active = false;
                        curve_ctrl.Reset();
                        sw_fan_ctrl.Reset();
                        curve_last_lvls.clear();
                        if (local.bios_ready) {
                            if (should_run_profile_auto_fans(current_profile)) {
                                OmenHardware hw(bios);
                                hw.EnterSoftwareFanControl(current_profile, local_caps.design.thermal_policy_version, err);
                                step_fan_curve(true);
                                local.status_msg = L"Custom Fan Curve disabled (Profile Auto active).";
                            } else {
                                OmenHardware hw(bios);
                                hw.SetFanAuto(current_profile, local_caps.design.thermal_policy_version, err);
                                local.status_msg = L"Custom Fan Curve disabled (BIOS Auto restored).";
                            }
                        } else {
                            local.status_msg = L"Custom Fan Curve disabled.";
                        }
                    }
                    dirty_cmd = true;
                    break;

                case HwCmdKind::UpdateFanCurve:
                    curve_points = cmd.curve_points;
                    SanitizeFanCurve(curve_points);
                    if (local.fan_curve_active) {
                        curve_ctrl.Reset();
                        step_fan_curve(true);
                        dirty_cmd = true;
                    }
                    break;

                case HwCmdKind::UpdateAutomationConfig:
                    auto_cfg = cmd.auto_cfg;
                    auto_exe_list = ParseExeWatchList(auto_cfg.game_boost_exes);
                    if (run_automation(true)) dirty_cmd = true;
                    break;

                case HwCmdKind::PowerSourceChanged:
                    local.tel = PollSystemTelemetry(cpu_sampler, nvml, &acpi_thermal);
                    QueryPrimaryDisplayMode(local.disp_info);
                    if (!run_automation(false)) {
                        step_fan_curve(true);
                    }
                    dirty_cmd = true;
                    break;

                case HwCmdKind::SystemResumed: {
                    // Re-sync EC/BIOS states that HP firmware resets across Modern Standby / Sleep.
                    local.tel = PollSystemTelemetry(cpu_sampler, nvml, &acpi_thermal);
                    QueryPrimaryDisplayMode(local.disp_info);
                    if (local.monitors_scanned) {
                        local.external_monitors = EnumerateExternalMonitors();
                    }
                    cached_rgb_buf.clear();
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
                        hw.SetIdleBacklight(idle_backlight_off, err);
                        if (anim_cfg.effect == RgbEffect::Static && local_caps.wmi_rgb_zone_count > 0) {
                            hw.WriteFourZoneColorsCached(cached_rgb_buf, local.zone_colors, err);
                        }
                        if (local_caps.wmi_backlight_supported) {
                            hw.SetBacklight(local.backlight.enabled, local.backlight.brightness, err);
                        }
                        const bool was_max_fan = local.max_fan_on;
                        apply_profile(current_profile, false);
                        if (was_max_fan && local_caps.max_fan_supported) {
                            std::wstring merr;
                            local.max_fan_on = hw.SetMaxFan(true, merr);
                        }
                    } else if (hid_lamp_idx >= 0 && anim_cfg.effect == RgbEffect::Static) {
                        const RgbColor& c = local.zone_colors.zones[0];
                        uint8_t pct = local.backlight.enabled ? local.backlight.brightness : 0u;
                        uint8_t inten = static_cast<uint8_t>((pct * 255) / 100);
                        SetLampArraySolidColor(hid_devs[hid_lamp_idx], c.r, c.g, c.b, inten, err);
                    }
                    if (anim_cfg.effect != RgbEffect::Static && local.backlight.enabled) {
                        next_anim = clock::now();
                    }
                    run_automation(true);
                    dirty_cmd = true;
                    break;
                }

                case HwCmdKind::DisplayChanged:
                    QueryPrimaryDisplayMode(local.disp_info);
                    if (local.monitors_scanned) {
                        local.external_monitors = EnumerateExternalMonitors();
                    }
                    dirty_cmd = true;
                    break;

                case HwCmdKind::NotifyUserHz:
                    QueryPrimaryDisplayMode(local.disp_info);
                    auto_engine.NotifyUserHz(cmd.u32_val, local.tel.on_ac_power);
                    dirty_cmd = true;
                    break;

                case HwCmdKind::ApplyBiosPowerLimits:
                    if (local.bios_ready) {
                        BiosPowerLimits lim = cmd.bios_power;
                        SanitizeBiosPowerLimits(lim, local_caps.design.shipping_adapter_watts,
                                                local_caps.design.two_byte_power_limit_supported);
                        OmenHardware hw(bios);
                        bool use2b = local_caps.design.two_byte_power_limit_supported;
                        std::wstring e1, e2, e3;
                        bool ok1 = hw.SetCpuPowerLimits(
                            lim.pl1_watts, lim.pl2_watts, use2b, e1,
                            IsIntelCpuName(local_sys_info.cpu_name));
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
                        dirty_cmd = true;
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
                        dirty_cmd = true;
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
                    dirty_cmd = true;
                    break;

                case HwCmdKind::SetLoadLine:
                    if (local.bios_ready && local_caps.load_line_supported) {
                        OmenHardware hw(bios);
                        if (hw.SetLoadLine(cmd.value, local_caps.design.load_line_levels, err)) {
                            local_caps.current_load_line = cmd.value;
                            local.current_load_line = cmd.value;
                            sync_caps();
                            local.status_msg = L"BIOS CPU Load-Line Calibration set to Level " +
                                               std::to_wstring(cmd.value) + L" / " +
                                               std::to_wstring(local_caps.design.load_line_levels) + L".";
                        } else {
                            local.status_msg = L"Load-Line update failed: " + err;
                        }
                        dirty_cmd = true;
                    }
                    break;

                case HwCmdKind::RefreshNvApi:
                    refresh_nvapi_now();
                    dirty_cmd = true;
                    break;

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
                    dirty_cmd = true;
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
                    dirty_cmd = true;
                    break;
                }

                case HwCmdKind::StartCleanCreek:
                    if (local.bios_ready && !local.clean_creek_running) {
                        if (!local_caps.clean_creek_supported && !local_caps.legacy_clean_creek_supported) {
                            local.status_msg = L"CleanCreek reverse-fan cleaning is not supported by this BIOS.";
                            dirty_cmd = true;
                            break;
                        }
                        OmenHardware hw(bios);
                        local.tel = PollSystemTelemetry(cpu_sampler, nvml, &acpi_thermal);
                        local.bios_sensors = hw.GetBiosSensors();
                        std::wstring reason;
                        if (!CheckCleanCreekSafety(local.tel.on_ac_power,
                                                   local.tel.cpu_temp_c,
                                                   local.tel.nv.available ? local.tel.nv.temp_c : -1,
                                                   ActiveIrTempC(local_caps, local.bios_sensors), reason)) {
                            local.status_msg = L"CleanCreek blocked: " + reason;
                            dirty_cmd = true;
                            break;
                        }
                        if (local_caps.clean_creek_supported) {
                            local.max_fan_on = false;
                            local.manual_fan_active = false;
                            local.fan_curve_active = false;
                            SetCleanCreekDirtyFlag(true);
                            if (hw.StartModernCleanCreek(local_caps.fan_count, local_caps.clean_creek_fan_mask, 30, err)) {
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
                        dirty_cmd = true;
                    }
                    break;

                case HwCmdKind::StopCleanCreek:
                    stop_clean_creek(L"CleanCreek stopped; BIOS Auto fans restored.");
                    dirty_cmd = true;
                    break;

                case HwCmdKind::ScanMonitors:
                    local.external_monitors = EnumerateExternalMonitors();
                    local.monitors_scanned = true;
                    local.status_msg = local.external_monitors.empty()
                                           ? L"No DDC/CI external monitors detected."
                                           : (L"Detected " + std::to_wstring(local.external_monitors.size()) +
                                              L" DDC/CI external monitor(s).");
                    dirty_cmd = true;
                    break;

                case HwCmdKind::SetMonitorBrightness:
                    if (SetExternalMonitorBrightness(cmd.u32_val, cmd.value, err)) {
                        if (cmd.u32_val < local.external_monitors.size()) {
                            local.external_monitors[cmd.u32_val].brightness = cmd.value;
                        }
                        local.status_msg = L"Monitor brightness set to " + std::to_wstring(cmd.value) + L"%.";
                    } else {
                        local.status_msg = err;
                    }
                    dirty_cmd = true;
                    break;

                case HwCmdKind::SetMonitorContrast:
                    if (SetExternalMonitorContrast(cmd.u32_val, cmd.value, err)) {
                        if (cmd.u32_val < local.external_monitors.size()) {
                            local.external_monitors[cmd.u32_val].contrast = cmd.value;
                        }
                        local.status_msg = L"Monitor contrast set to " + std::to_wstring(cmd.value) + L"%.";
                    } else {
                        local.status_msg = err;
                    }
                    dirty_cmd = true;
                    break;

                case HwCmdKind::SetMonitorVcp:
                    if (SetExternalMonitorVcp(cmd.u32_val, cmd.value, cmd.vcp_val, err)) {
                        if (cmd.u32_val < local.external_monitors.size()) {
                            if (cmd.value == vcp::kColorPreset) {
                                local.external_monitors[cmd.u32_val].preset_code = static_cast<uint8_t>(cmd.vcp_val);
                            } else if (cmd.value == vcp::kInputSource) {
                                local.external_monitors[cmd.u32_val].input_code = static_cast<uint8_t>(cmd.vcp_val);
                            }
                        }
                        local.status_msg = cmd.text.empty() ? L"Monitor setting applied." : cmd.text;
                    } else {
                        local.status_msg = err;
                    }
                    dirty_cmd = true;
                    break;

                case HwCmdKind::SetGpuPower:
                    if (local.bios_ready && local_caps.gpu_power_supported) {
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
                                    current_profile, local_caps.design.shipping_adapter_watts,
                                    local_caps.design.two_byte_power_limit_supported,
                                    local_caps.design.default_concurrent_tdp);
                                std::wstring terr;
                                if (pt.concurrent_tdp > 0) {
                                    hw.SetConcurrentTdp(pt.concurrent_tdp, terr);
                                }
                            }
                            local.status_msg = L"GPU power budget set to " + cmd.text + L".";
                        } else {
                            local.status_msg = L"GPU power failed: " + err;
                        }
                        dirty_cmd = true;
                    }
                    break;

                case HwCmdKind::SetStaticColors: {
                    local.zone_colors = cmd.colors;
                    anim_cfg.base_colors = cmd.colors;
                    if (cmd.flag) {  // stop animation & write static
                        anim_cfg.effect = RgbEffect::Static;
                        if (cmd.seq > applied_anim_seq) applied_anim_seq = cmd.seq;
                        has_last_hw_frame = false;
                        if (local.bios_ready && local_caps.wmi_rgb_zone_count > 0) {
                            OmenHardware hw(bios);
                            if (hw.SetFourZoneColors(local.zone_colors, err)) {
                                if (!local.backlight.enabled) {
                                    local.backlight.enabled = true;
                                    if (local.backlight.brightness == 0) local.backlight.brightness = 100;
                                    if (local_caps.wmi_backlight_supported) {
                                        hw.SetBacklight(true, local.backlight.brightness, err);
                                    }
                                }
                                local.status_msg = L"Keyboard colors applied.";
                            } else {
                                local.status_msg = L"RGB write failed: " + err;
                            }
                        } else if (hid_lamp_idx >= 0) {
                            if (!local.backlight.enabled) {
                                local.backlight.enabled = true;
                                if (local.backlight.brightness == 0) local.backlight.brightness = 100;
                            }
                            const RgbColor& c = local.zone_colors.zones[0];
                            uint8_t inten = static_cast<uint8_t>((local.backlight.brightness * 255) / 100);
                            if (SetLampArraySolidColor(hid_devs[hid_lamp_idx], c.r, c.g, c.b, inten, err)) {
                                local.status_msg = L"Applied color via USB HID LampArray.";
                            } else {
                                local.status_msg = L"USB HID RGB write failed: " + err;
                            }
                        }
                    }
                    dirty_cmd = true;
                    break;
                }

                case HwCmdKind::SetBacklight: {
                    bool target = cmd.flag;
                    uint8_t lvl = local.backlight.brightness == 0 ? 100 : local.backlight.brightness;
                    if (local.bios_ready && local_caps.wmi_backlight_supported) {
                        OmenHardware hw(bios);
                        if (!hw.SetBacklight(target, lvl, err)) {
                            local.status_msg = L"Backlight toggle failed: " + err;
                            dirty_cmd = true;
                            break;
                        }
                    } else if (hid_lamp_idx >= 0) {
                        const RgbColor& c = local.zone_colors.zones[0];
                        uint8_t inten = target ? static_cast<uint8_t>((lvl * 255) / 100) : 0u;
                        if (!SetLampArraySolidColor(hid_devs[hid_lamp_idx], c.r, c.g, c.b, inten, err)) {
                            local.status_msg = L"USB HID backlight toggle failed: " + err;
                            dirty_cmd = true;
                            break;
                        }
                    }
                    local.backlight.enabled = target;
                    if (target && local.backlight.brightness == 0) local.backlight.brightness = lvl;
                    if (target && anim_cfg.effect != RgbEffect::Static) {
                        has_last_hw_frame = false;
                        next_anim = clock::now();
                    }
                    local.status_msg = target ? L"Keyboard backlight ON." : L"Keyboard backlight OFF.";
                    dirty_cmd = true;
                    break;
                }

                case HwCmdKind::SetBrightness: {
                    uint8_t pct = std::clamp<uint8_t>(cmd.value, 0, 100);
                    bool target_on = (pct > 0);
                    bool ok = true;
                    if (local.bios_ready && local_caps.wmi_backlight_supported) {
                        OmenHardware hw(bios);
                        ok = hw.SetBacklight(target_on, pct, err);
                    } else if (hid_lamp_idx >= 0) {
                        const RgbColor& c = local.zone_colors.zones[0];
                        uint8_t inten = static_cast<uint8_t>((pct * 255) / 100);
                        ok = SetLampArraySolidColor(hid_devs[hid_lamp_idx], c.r, c.g, c.b, inten, err);
                    }
                    if (ok) {
                        local.backlight.brightness = pct;
                        local.backlight.enabled = target_on;
                        if (target_on && anim_cfg.effect != RgbEffect::Static) {
                            has_last_hw_frame = false;
                            next_anim = clock::now();
                        }
                        local.status_msg = L"Keyboard brightness: " + std::to_wstring(pct) + L"%.";
                    } else {
                        local.status_msg = L"Keyboard brightness failed: " + err;
                    }
                    dirty_cmd = true;
                    break;
                }

                case HwCmdKind::SetIdleBacklight:
                    idle_backlight_off = cmd.flag;
                    if (local.bios_ready) {
                        OmenHardware hw(bios);
                        if (hw.SetIdleBacklight(cmd.flag, err)) {
                            local.status_msg = cmd.flag ? L"BIOS keyboard idle auto-off enabled."
                                                        : L"BIOS keyboard idle auto-off disabled.";
                        } else {
                            local.status_msg = L"Idle auto-off failed: " + err;
                        }
                        dirty_cmd = true;
                    }
                    break;

                case HwCmdKind::SetAnimEffect:
                    anim_cfg.speed = cmd.value;
                    anim_cfg.reverse = cmd.flag;
                    start_anim(cmd.effect, true);
                    if (cmd.seq > applied_anim_seq) applied_anim_seq = cmd.seq;
                    next_anim = clock::now();
                    dirty_cmd = true;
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
                        local.effective_profile = current_profile;
                        local.applied_profile_seq = applied_profile_seq;
                        local.active_anim_effect = anim_cfg.effect;
                        local.applied_anim_seq = applied_anim_seq;
                        local.nvapi_eco_cap_active = gpu_tuning.eco_fps_cap_active;
                        local.nvapi_saved_pre_eco_fps = gpu_tuning.saved_pre_eco_fps;
                        {
                            std::lock_guard<std::mutex> lk(st->snap_mtx);
                            st->gpu_result_ok = ok;
                            st->gpu_result_msg = ok ? L"" : err;
                            st->shared_snap = local;
                        }
                        post_ui(WM_APP_GPU_RESULT);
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
                    dirty_cmd = true;
                    break;
                }

                case HwCmdKind::ToggleOfficialHub: {
                    bool disable = cmd.flag;
                    bool ok = disable ? DisableOfficialOmenHub(err) : RestoreOfficialOmenHub(err);
                    local_hub_status = QueryOfficialHubStatus();
                    sync_hub();
                    if (ok) {
                        local.status_msg = disable
                                               ? L"Official OMEN Hub & HP services disabled (enforced on boot, cleanly reversible)."
                                               : L"Official OMEN Hub & HP services cleanly restored.";
                    } else {
                        local.status_msg = err;
                    }
                    dirty_cmd = true;
                    break;
                }

                case HwCmdKind::OptimizerScan: {
                    local.opt_busy = true;
                    local.status_msg = L"Scanning temp & cache folders...";
                    publish(true);
                    local_opt_scan = ScanOptimizerTargets(kAllCleanMask, &st->stop_workers);
                    sync_opt_scan();
                    local.opt_has_scan = true;
                    local.opt_has_clean = false;
                    local.opt_busy = false;
                    local.status_msg = L"Scan complete: " + FormatBytesHuman(local_opt_scan.total_bytes) +
                                       L" across " + std::to_wstring(local_opt_scan.total_files) +
                                       L" files (" + std::to_wstring(local_opt_scan.elapsed_ms) + L" ms).";
                    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
                    dirty_cmd = true;
                    break;
                }

                case HwCmdKind::OptimizerClean: {
                    uint32_t mask = cmd.u32_val & kAllCleanMask;
                    if (mask == 0) break;
                    local.opt_busy = true;
                    local.status_msg = L"Cleaning selected temp & cache targets...";
                    publish(true);
                    local_opt_clean = CleanOptimizerTargets(mask, &st->stop_workers);
                    sync_opt_clean();
                    // Quickly re-scan cleaned categories so remaining locked-file totals stay accurate.
                    OptimizerScanSummary after = ScanOptimizerTargets(mask, &st->stop_workers);
                    if (!local.opt_has_scan) {
                        local_opt_scan = after;
                        local.opt_has_scan = true;
                    } else {
                        local_opt_scan.total_bytes = 0;
                        local_opt_scan.total_files = 0;
                        for (size_t i = 0; i < kCleanCategoryCount; ++i) {
                            if ((mask & (1u << i)) != 0) {
                                local_opt_scan.categories[i] = after.categories[i];
                            }
                            local_opt_scan.total_bytes += local_opt_scan.categories[i].bytes;
                            local_opt_scan.total_files += local_opt_scan.categories[i].files;
                        }
                    }
                    sync_opt_scan();
                    local.opt_has_clean = true;
                    local.opt_busy = false;
                    local.status_msg = L"Cleaned " + FormatBytesHuman(local_opt_clean.total_freed_bytes) +
                                       L" (" + std::to_wstring(local_opt_clean.total_deleted_files) +
                                       L" files deleted in " + std::to_wstring(local_opt_clean.elapsed_ms) + L" ms).";
                    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
                    dirty_cmd = true;
                    break;
                }

                case HwCmdKind::OptimizerBoostRam: {
                    local.opt_busy = true;
                    local.status_msg = L"Flushing standby memory & trimming idle processes...";
                    publish(true);
                    local.opt_ram = BoostMemoryFast(local.auto_active_game);
                    local.tel = PollSystemTelemetry(cpu_sampler, nvml, &acpi_thermal);
                    local.opt_has_ram = true;
                    local.opt_busy = false;
                    std::wstring msg = L"RAM Boost: ";
                    if (local.opt_ram.freed_mb > 0) {
                        msg += L"+" + std::to_wstring(local.opt_ram.freed_mb) + L" MB available";
                    } else {
                        msg += L"Memory already lean";
                    }
                    msg += L" (" + std::to_wstring(local.opt_ram.trimmed_procs) + L" apps trimmed";
                    if (local.opt_ram.standby_purged) msg += L", standby purged";
                    msg += L" in " + std::to_wstring(local.opt_ram.elapsed_ms) + L" ms).";
                    local.status_msg = msg;
                    dirty_cmd = true;
                    break;
                }
            }
        }

        auto now = clock::now();

        // 2. Step RGB animation frame if due (paused completely when backlight is OFF!)
        if (anim_cfg.effect != RgbEffect::Static && local.backlight.enabled && now >= next_anim) {
            LARGE_INTEGER ctr{};
            QueryPerformanceCounter(&ctr);
            double elapsed = static_cast<double>(ctr.QuadPart - anim_start.QuadPart) /
                             static_cast<double>(anim_freq.QuadPart);

            anim_cfg.base_colors = local.zone_colors;
            anim_cfg.thermal_temp_c = local.last_temp_c;
            FourZoneColors frame = EvaluateRgbAnimation(anim_cfg, elapsed);

            const bool frame_changed = !has_last_hw_frame || !FourZoneColorsEqual(frame, last_hw_frame);
            if (frame_changed) {
                std::wstring err;
                if (local.bios_ready && local_caps.wmi_rgb_zone_count > 0) {
                    OmenHardware hw(bios);
                    hw.WriteFourZoneColorsCached(cached_rgb_buf, frame, err);
                } else if (hid_lamp_idx >= 0) {
                    uint8_t inten = static_cast<uint8_t>((local.backlight.brightness * 255) / 100);
                    SetLampArraySolidColor(hid_devs[hid_lamp_idx],
                                           frame.zones[0].r, frame.zones[0].g, frame.zones[0].b, inten, err);
                }
                last_hw_frame = frame;
                has_last_hw_frame = true;

                {
                    std::lock_guard<std::mutex> lk(st->snap_mtx);
                    st->shared_anim_frame = frame;
                }
                int pg = st->ui_page.load(std::memory_order_relaxed);
                if (st->ui_visible.load(std::memory_order_relaxed) && (pg == 0 || pg == 2)) {
                    post_ui(WM_APP_ANIM_FRAME);
                }
            }

            int step_ms = (anim_cfg.effect == RgbEffect::ThermalVitals)
                              ? 500
                              : ((local.bios_ready && local_caps.wmi_rgb_zone_count > 0) ? 66 : 40);
            next_anim = now + std::chrono::milliseconds(step_ms);
        }

        // 3. Periodic telemetry poll (throttles heavy ACPI BIOS calls & cadence when hidden in tray!)
        if (now >= next_telemetry) {
            local.tel = PollSystemTelemetry(cpu_sampler, nvml, &acpi_thermal);

            bool vis = st->ui_visible.load(std::memory_order_relaxed);
            int pg = st->ui_page.load(std::memory_order_relaxed);
            bool hud_on = st->hud_enabled.load(std::memory_order_relaxed);
            if (local.bios_ready) {
                OmenHardware hw(bios);
                std::wstring err;
                if ((vis && (pg == 0 || pg == 1)) || hud_on) {
                    hw.GetFanSpeeds(local.fan_rpms, err, local_caps.fan_count);
                }
                bool need_bios_sensors =
                    (vis && pg == 1) ||
                    local.fan_curve_active ||
                    local.profile_fan_active ||
                    (!local.tel.nv.available && local.tel.cpu_temp_c < 0 &&
                     anim_cfg.effect == RgbEffect::ThermalVitals && local.backlight.enabled);
                bool bg_gov_sensor_due =
                    adaptive_cfg.enabled && local.tel.on_ac_power && now >= next_bg_bios_sensors;
                if (need_bios_sensors || bg_gov_sensor_due) {
                    local.bios_sensors = hw.GetBiosSensors();
                    next_bg_bios_sensors = now + std::chrono::seconds(30);
                }
                if (vis && pg == 1) {
                    local.power_diag = hw.GetPowerDiagnostics();
                }
            }

            {
                int active_ir = ActiveIrTempC(local_caps, local.bios_sensors);
                auto sr = ResolveFanCurveSensor(
                    local.tel.cpu_temp_c,
                    local.tel.nv.available ? local.tel.nv.temp_c : -1,
                    active_ir,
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
            if (run_automation(false)) dirty_cmd = true;

            dirty_tel = true;
            const bool need_fast_poll =
                vis || hud_on ||
                local.fan_curve_active || local.profile_fan_active ||
                local.clean_creek_running ||
                (local.bios_ready && adaptive_cfg.enabled && local.tel.on_ac_power &&
                 (current_profile == ThermalProfile::Balanced ||
                  current_profile == ThermalProfile::Performance ||
                  current_profile == ThermalProfile::Unleashed)) ||
                (anim_cfg.effect == RgbEffect::ThermalVitals && local.backlight.enabled) ||
                (auto_cfg.game_boost_enabled && local.tel.on_ac_power);
            next_telemetry = now + std::chrono::milliseconds(need_fast_poll ? 2000 : 10000);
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
                                       ActiveIrTempC(local_caps, local.bios_sensors), reason)) {
                stop_clean_creek(L"CleanCreek aborted: " + reason);
            } else if (now >= clean_creek_end) {
                stop_clean_creek(L"CleanCreek complete. Fans restored to BIOS Auto.");
            } else {
                auto rem = std::chrono::duration_cast<std::chrono::seconds>(clean_creek_end - now).count();
                local.clean_creek_remaining_sec = static_cast<int>(std::max<long long>(1, rem));
                next_cc_tick = now + std::chrono::seconds(1);
            }
            dirty_cmd = true;
        }

        // 5. Manual fan 25-second BIOS watchdog keepalive
        if (local.bios_ready && local.manual_fan_active && !local.clean_creek_running &&
            !manual_fan_levels.empty() && now >= next_fan_keepalive) {
            OmenHardware hw(bios);
            std::wstring err;
            if (local_caps.desktop_sw_fan_supported) {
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

        // 7. One-shot +12s post-boot guard sweep: catches delayed HP services/UWP tasks that launch
        //    late during logon and re-applies lighting & thermal/fan policy if firmware/HP overwrote it.
        if (boot_sweep_pending && now >= boot_sweep_at) {
            boot_sweep_pending = false;
            bool killed_any = false;
            if (IsOfficialHubDisabledInConfig() && IsProcessElevated()) {
                std::wstring herr;
                EnforceOfficialOmenHubDisabled(killed_any, herr);
                local_hub_status = QueryOfficialHubStatus();
                sync_hub();
                dirty_cmd = true;
            }
            if (killed_any && local.bios_ready) {
                const bool was_max_fan = local.max_fan_on;
                apply_profile(current_profile, false);
                if (was_max_fan && local_caps.max_fan_supported) {
                    OmenHardware hw(bios);
                    std::wstring merr;
                    local.max_fan_on = hw.SetMaxFan(true, merr);
                }
                dirty_cmd = true;
            }
            if (boot_lighting_restored) {
                bool drifted = killed_any;
                if (!drifted && anim_cfg.effect == RgbEffect::Static &&
                    local.bios_ready && local_caps.wmi_rgb_zone_count > 0) {
                    OmenHardware hw(bios);
                    std::wstring lerr;
                    FourZoneColors live_c{};
                    if (hw.GetFourZoneColors(live_c, lerr)) {
                        if (local_caps.wmi_rgb_zone_count == 1) {
                            if (live_c.zones[0] != local.zone_colors.zones[0]) drifted = true;
                        } else if (!FourZoneColorsEqual(live_c, local.zone_colors)) {
                            drifted = true;
                        }
                    }
                    BacklightState live_bl{};
                    if (!drifted && local_caps.wmi_backlight_supported && hw.GetBacklight(live_bl, lerr)) {
                        if (live_bl.enabled != local.backlight.enabled ||
                            (local.backlight.enabled && live_bl.brightness != local.backlight.brightness)) {
                            drifted = true;
                        }
                    }
                }
                if (drifted) {
                    apply_current_lighting(false, anim_cfg.effect);
                    if (anim_cfg.effect != RgbEffect::Static && local.backlight.enabled) {
                        has_last_hw_frame = false;
                        next_anim = clock::now();
                    }
                    dirty_cmd = true;
                }
            }
            if (!st->ui_visible.load(std::memory_order_relaxed) &&
                !st->hud_enabled.load(std::memory_order_relaxed)) {
                SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
            }
        }

        if (dirty_cmd) {
            publish(true);
        } else if (dirty_tel) {
            publish(false);
        }
    }

    // Safely restore Eco 60 FPS cap, CleanCreek, or BIOS Auto fans when BadOmen shuts down cleanly.
    if (gpu_tuning.eco_fps_cap_active) {
        std::wstring nerr;
        uint32_t restore = IsValidMaxFrameRate(gpu_tuning.saved_pre_eco_fps)
                               ? gpu_tuning.saved_pre_eco_fps : 0u;
        if (nvapi.SetMaxFrameRate(restore, nerr)) {
            gpu_tuning.eco_fps_cap_active = false;
            persist_eco_fps_state();
            {
                std::lock_guard<std::mutex> lk(st->snap_mtx);
                st->shared_snap.nvapi_eco_cap_active = false;
                st->shared_snap.nvapi_saved_pre_eco_fps = gpu_tuning.saved_pre_eco_fps;
            }
        }
    }
    if (local.clean_creek_running) {
        stop_clean_creek(L"CleanCreek stopped on exit.");
    } else if (local.bios_ready && (local.fan_curve_active || local.manual_fan_active || local.profile_fan_active)) {
        OmenHardware hw(bios);
        std::wstring err;
        hw.SetFanAuto(current_profile, local_caps.design.thermal_policy_version, err);
    }
}

// ============================================================================
// Background Worker #2: Blocking BIOS Event Watcher (OMEN Key / Fn+P / Fn+F4)
// (0% idle CPU, <1ms latency on Fn+P & OMEN Key, auto-reconnects on WMI reset)
// ============================================================================

void BiosEventWorkerMain(AppState* st) {
    if (!IsProcessElevated()) return;
    ComScope com(COINIT_MULTITHREADED);

    constexpr HRESULT kWbemSTimedout = static_cast<HRESULT>(0x00040004L);

    auto interruptible_sleep = [&](std::chrono::milliseconds dur) {
        std::unique_lock<std::mutex> lk(st->cmd_mtx);
        st->cmd_cv.wait_for(lk, dur, [&] {
            return st->stop_workers.load(std::memory_order_acquire);
        });
    };

    HpWmiBios ev_bios;
    bool watching = false;
    int backoff_ms = 1000;

    while (!st->stop_workers.load(std::memory_order_acquire)) {
        if (!watching) {
            ev_bios.Disconnect();
            std::wstring err;
            if (SUCCEEDED(ev_bios.Connect(err)) && SUCCEEDED(ev_bios.StartEventWatch(err))) {
                watching = true;
                backoff_ms = 1000;
            } else {
                interruptible_sleep(std::chrono::milliseconds(backoff_ms));
                backoff_ms = std::min(backoff_ms * 2, 15000);
                continue;
            }
        }

        BiosEvent ev{};
        HRESULT hr = S_OK;
        if (ev_bios.PollEvent(ev, 500, &hr)) {
            if (!st->stop_workers.load(std::memory_order_acquire)) {
                HWND target = st->post_hwnd.load(std::memory_order_acquire);
                if (target) {
                    PostMessageW(target, WM_APP_BIOS_EVENT,
                                 static_cast<WPARAM>(ev.event_id),
                                 static_cast<LPARAM>(ev.event_data));
                }
            }
        } else if (hr != kWbemSTimedout) {
            // WMI transport/service error or completed enumerator: back off and reconnect
            // cleanly instead of spinning at 100% CPU forever.
            watching = false;
            interruptible_sleep(std::chrono::milliseconds(backoff_ms));
            backoff_ms = std::min(backoff_ms * 2, 15000);
        }
    }
}


}  // namespace badomen::gui
