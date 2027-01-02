#include "gui/gui_state.h"

namespace badomen::gui {

std::array<ProfileSlot, 4> GetProfileSlots(const SharedSnapshot& s) {
    bool has_unleashed = (!s.bios_ready || s.caps->design.extreme_mode_supported);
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

ThermalProfile DisplayedProfile(const AppState& st) {
    if (st.ui.bios_ready && st.ui.effective_profile != ThermalProfile::Unknown) {
        return st.ui.effective_profile;
    }
    return st.cfg.thermal_profile;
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

void SyncSnapshotFromWorker(AppState& st) {
    uint8_t saved_fan_pct = st.ui.manual_fan_pct;
    uint8_t saved_bright = st.ui.backlight.brightness;
    ThermalProfile saved_eff_prof = st.ui.effective_profile;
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
        st.ui = st.shared_snap;
    }

    // Keep worker-owned NVAPI Eco FPS crash-recovery state synced into st.cfg.
    st.cfg.gpu_tuning.eco_fps_cap_active = st.ui.nvapi_eco_cap_active;
    st.cfg.gpu_tuning.saved_pre_eco_fps = st.ui.nvapi_saved_pre_eco_fps;

    const uint64_t pending_anim = st.anim_req_seq.load(std::memory_order_acquire);
    if (st.ui.applied_anim_seq >= pending_anim) {
        st.anim_cfg.effect = st.ui.active_anim_effect;
    }
    if (st.anim_cfg.effect == RgbEffect::Static) {
        st.displayed_colors = st.ui.zone_colors;
    }

    // Never clobber saved AC preference during temporary Auto-Eco / Game Auto-Boost
    // or while a user-initiated ApplyProfile command is still in flight.
    const uint64_t pending_prof = st.profile_req_seq.load(std::memory_order_acquire);
    if (st.ui.applied_profile_seq < pending_prof) {
        st.ui.effective_profile = saved_eff_prof;
    } else if (st.ui.bios_ready &&
               st.ui.effective_profile != ThermalProfile::Unknown &&
               !st.ui.auto_battery_eco_active &&
               !st.ui.auto_game_boost_active) {
        st.cfg.thermal_profile = st.ui.effective_profile;
    }

    // Preserve live slider thumb position if user is actively dragging it.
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

void EnqueueCmd(AppState& st, HwCmd cmd, bool coalesce_same_kind) {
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


// ============================================================================
// Non-Blocking UI Action Dispatchers
// ============================================================================

void DispatchProfile(AppState& st, ThermalProfile prof) {
    if (!st.ui.bios_ready) {
        SetUiStatusLocal(st, L"Run as Administrator to change BIOS thermal profile.");
        return;
    }
    uint64_t seq = st.profile_req_seq.fetch_add(1, std::memory_order_acq_rel) + 1;
    st.cfg.thermal_profile = prof;
    st.ui.effective_profile = prof;
    PersistConfig(st);
    UpdateTrayTooltip(st);
    SetUiStatusLocal(st, L"Switching profile to " + std::wstring(ThermalProfileName(prof)) + L"...");

    HwCmd c{};
    c.kind = HwCmdKind::ApplyProfile;
    c.seq = seq;
    c.profile = prof;
    c.flag = st.cfg.sync_win_power;
    EnqueueCmd(st, std::move(c));
}

void DispatchAnimation(AppState& st, RgbEffect eff) {
    uint64_t seq = st.anim_req_seq.fetch_add(1, std::memory_order_acq_rel) + 1;
    st.anim_cfg.effect = eff;
    if (eff == RgbEffect::Static) {
        st.displayed_colors = st.ui.zone_colors;
    }
    PersistConfig(st);
    UpdateTrayTooltip(st);
    RequestRepaint(st);

    HwCmd c{};
    c.kind = HwCmdKind::SetAnimEffect;
    c.seq = seq;
    c.effect = eff;
    c.value = st.anim_cfg.speed;
    c.flag = st.anim_cfg.reverse;
    EnqueueCmd(st, std::move(c), true);
}

void DispatchStaticPalette(AppState& st, bool stop_anim) {
    uint64_t seq = 0;
    if (stop_anim) {
        seq = st.anim_req_seq.fetch_add(1, std::memory_order_acq_rel) + 1;
        st.anim_cfg.effect = RgbEffect::Static;
    }
    st.displayed_colors = st.ui.zone_colors;
    PersistConfig(st);
    RequestRepaint(st);

    HwCmd c{};
    c.kind = HwCmdKind::SetStaticColors;
    c.seq = seq;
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
    st.ui.fan_curve_active = enable && st.ui.bios_ready && CanSoftwareFanControl(*st.ui.caps);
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
    st.cfg.fan_curve_bank.Active().points = st.cfg.fan_curve_points;
    if (persist) PersistConfig(st);
    HwCmd c{};
    c.kind = HwCmdKind::UpdateFanCurve;
    c.curve_points = st.cfg.fan_curve_points;
    EnqueueCmd(st, std::move(c), true);
}

void SelectFanCurveSlot(AppState& st, uint8_t slot_idx, bool activate_custom) {
    if (slot_idx >= kFanCurveProfileCount) return;
    st.cfg.fan_curve_bank.active_slot = slot_idx;
    st.cfg.fan_curve_points = st.cfg.fan_curve_bank.Active().points;
    if (activate_custom) {
        DispatchFanCurveEnabled(st, true);
    } else {
        DispatchFanCurvePoints(st, true);
    }
    SetUiStatusLocal(st, L"Fan curve profile selected: " + st.cfg.fan_curve_bank.Active().name + L".");
}

void ResetFanCurveSlotAction(AppState& st) {
    uint8_t idx = st.cfg.fan_curve_bank.active_slot;
    if (idx >= kFanCurveProfileCount) idx = 0;
    st.cfg.fan_curve_bank.slots[idx] = GetDefaultFanCurveSlot(idx);
    st.cfg.fan_curve_points = st.cfg.fan_curve_bank.slots[idx].points;
    DispatchFanCurvePoints(st, true);
    SetUiStatusLocal(st, L"Fan curve slot reset to default (" + st.cfg.fan_curve_bank.slots[idx].name + L").");
}

void ImportFanCurveAction(AppState& st) {
    wchar_t file_buf[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = st.hwnd;
    ofn.lpstrFilter = L"BadOmen Fan Curve (*.json;*.txt)\0*.json;*.txt\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Import Fan Curve Profile or Bundle";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;

    FanCurveImportResult res{};
    std::wstring err;
    if (!ImportFanCurveFile(file_buf, res, err)) {
        SetUiStatusLocal(st, L"Import failed: " + err);
        MessageBoxW(st.hwnd, err.c_str(), L"Fan Curve Import Error", MB_OK | MB_ICONERROR);
        return;
    }

    if (res.is_bundle) {
        st.cfg.fan_curve_bank = res.bundle;
        st.cfg.fan_curve_points = st.cfg.fan_curve_bank.Active().points;
        DispatchFanCurvePoints(st, true);
        SetUiStatusLocal(st, L"Imported all 4 fan curve profiles (active: " +
                                 st.cfg.fan_curve_bank.Active().name + L").");
    } else {
        auto& dst = st.cfg.fan_curve_bank.Active();
        dst = res.single;
        st.cfg.fan_curve_points = dst.points;
        DispatchFanCurvePoints(st, true);
        SetUiStatusLocal(st, L"Imported fan curve '" + dst.name + L"' into slot " +
                                 std::to_wstring(st.cfg.fan_curve_bank.active_slot + 1) + L".");
    }
}

void ExportFanCurveAction(AppState& st) {
    const auto& cur = st.cfg.fan_curve_bank.Active();
    std::wstring def_name = L"badomen-curve-" + cur.name + L".json";
    for (wchar_t& ch : def_name) {
        if (ch == L' ' || ch == L'/' || ch == L'\\' || ch == L':' || ch == L'*' || ch == L'?') ch = L'-';
    }
    wchar_t file_buf[MAX_PATH]{};
    wcsncpy_s(file_buf, def_name.c_str(), _TRUNCATE);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = st.hwnd;
    ofn.lpstrFilter = L"Single Profile JSON (*.json)\0*.json\0All 4 Profiles Bundle (*.json)\0*.json\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"json";
    ofn.lpstrTitle = L"Export Fan Curve Profile";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) return;

    bool bundle = (ofn.nFilterIndex == 2);
    std::string json = bundle
                           ? SerializeFanCurveBankJson(st.cfg.fan_curve_bank)
                           : SerializeFanCurveProfileJson(cur);
    std::wstring err;
    if (!ExportFanCurveFile(file_buf, json, err)) {
        SetUiStatusLocal(st, L"Export failed: " + err);
        MessageBoxW(st.hwnd, err.c_str(), L"Fan Curve Export Error", MB_OK | MB_ICONERROR);
        return;
    }
    SetUiStatusLocal(st, bundle ? L"Exported all 4 fan curve profiles to JSON."
                                : (L"Exported fan curve '" + cur.name + L"' to JSON."));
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
        if (st.ui.caps->wmi_rgb_zone_count <= 1 || (!st.ui.bios_ready && st.ui.has_hid_lamp)) {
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
        uint16_t psu = st.ui.caps->design.shipping_adapter_watts;
        bool two_b = st.ui.caps->design.two_byte_power_limit_supported;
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
        st.hovered_id = ID_NONE;
        st.ui_page.store(st.active_page, std::memory_order_relaxed);
        if (st.active_page == 5 && st.disp_subtab == 0 && !st.nvapi_auto_queried) {
            st.nvapi_auto_queried = true;
            EnqueueCmd(st, {HwCmdKind::RefreshNvApi}, true);
        }
        if (st.active_page == 6 && !st.opt_auto_scanned) {
            st.opt_auto_scanned = true;
            EnqueueCmd(st, {HwCmdKind::OptimizerScan}, true);
        }
        if (st.active_page == 7) {
            EnqueueCmd(st, {HwCmdKind::RefreshHubStatus}, true);
        }
        RequestRepaint(st);
        return;
    }
    if (id == ID_DASH_LIGHTING_CUSTOM) {
        st.active_page = 2;
        st.hovered_id = ID_NONE;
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
    if (id >= ID_CURVE_SLOT_BASE && id < ID_CURVE_SLOT_BASE + static_cast<int>(kFanCurveProfileCount)) {
        SelectFanCurveSlot(st, static_cast<uint8_t>(id - ID_CURVE_SLOT_BASE), false);
        return;
    }
    if (id == ID_CURVE_IMPORT) {
        ImportFanCurveAction(st);
        return;
    }
    if (id == ID_CURVE_EXPORT) {
        ExportFanCurveAction(st);
        return;
    }
    if (id == ID_CURVE_RESET) {
        ResetFanCurveSlotAction(st);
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
        if (st.ui.backlight.enabled && st.ui.backlight.brightness == 0) {
            st.ui.backlight.brightness = 100;
        }
        PersistConfig(st);
        UpdateTrayTooltip(st);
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
        st.hovered_id = ID_NONE;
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
        if (st.ui.bios_ready && st.ui.caps->load_line_supported) {
            int cur = (st.ui.current_load_line > 0)
                          ? st.ui.current_load_line : st.ui.caps->design.default_load_line;
            int next = std::clamp(cur + (id == ID_BTN_LLC_INC ? 1 : -1),
                                  1, static_cast<int>(st.ui.caps->design.load_line_levels));
            if (next != cur) {
                st.cfg.load_line_level = static_cast<uint8_t>(next);
                st.ui.current_load_line = static_cast<uint8_t>(next);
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
        st.hovered_id = ID_NONE;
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

    if (id == ID_OPT_BOOST_RAM) {
        SetUiStatusLocal(st, L"Boosting RAM...");
        EnqueueCmd(st, {HwCmdKind::OptimizerBoostRam}, true);
        return;
    }
    if (id == ID_OPT_SCAN) {
        SetUiStatusLocal(st, L"Scanning temp & cache folders...");
        EnqueueCmd(st, {HwCmdKind::OptimizerScan}, true);
        return;
    }
    if (id == ID_OPT_CLEAN) {
        if ((st.cfg.optimizer_clean_mask & kAllCleanMask) == 0) return;
        SetUiStatusLocal(st, L"Cleaning selected targets...");
        HwCmd c{};
        c.kind = HwCmdKind::OptimizerClean;
        c.u32_val = st.cfg.optimizer_clean_mask & kAllCleanMask;
        EnqueueCmd(st, std::move(c), true);
        return;
    }
    if (id >= ID_OPT_CAT_BASE && id < ID_OPT_CAT_BASE + static_cast<int>(kCleanCategoryCount)) {
        uint32_t bit = 1u << static_cast<uint32_t>(id - ID_OPT_CAT_BASE);
        st.cfg.optimizer_clean_mask ^= bit;
        PersistConfig(st);
        RequestRepaint(st);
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
        bool disable = !st.ui.hub_status->IsEffectivelyDisabled();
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


}  // namespace badomen::gui
