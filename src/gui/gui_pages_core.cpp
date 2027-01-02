// Remember how I said I'd go?
// I couldn't

#include "gui/gui_state.h"

namespace badomen::gui {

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

    const wchar_t* nav_labels[9] = {
        L"Dashboard", L"Performance", L"Lighting", L"Automation",
        L"Device", L"Displays", L"Optimizer", L"Settings", L"About"
    };
    const int nav_icons[9] = {0, 1, 2, 6, 3, 4, 8, 5, 7};
    for (int i = 0; i < 9; ++i) {
        float y = 66.0f + i * 35.0f;
        int id = ID_NAV_DASHBOARD + i;
        c.DrawNavItem(id, MakeRect(12.0f, y, sw - 12.0f, y + 30.0f),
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
        line2 += (u.caps->design.thermal_policy_version == ThermalPolicyVersion::V1) ? L"V1" : L"V0";
        if (!u.sys_info->baseboard_product.empty()) line2 += L" \u2022 " + u.sys_info->baseboard_product;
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

    int dash_ir_c = ActiveIrTempC(*u.caps, u.bios_sensors);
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
    } else if (dash_ir_c > 0) {
        float gp = std::clamp(static_cast<float>(dash_ir_c - 25) / 65.0f, 0.05f, 1.0f);
        RgbColor tc = TemperatureToColor(dash_ir_c);
        c.DrawArcGauge(x0 + col_w * 1.5f, cy, rad, gp, palette::FromRgb(tc),
                       std::to_wstring(dash_ir_c) + L"\u00B0C", L"CHASSIS", L"BIOS IR Sensor");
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
    ThermalProfile shown_prof = DisplayedProfile(st);
    float gap = 10.0f;
    float pw = (cw - 32.0f - gap * 3.0f) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        int id = ID_PERF_SLOT_BASE + i;
        float px = x0 + 16.0f + i * (pw + gap);
        c.DrawModeCard(id, MakeRect(px, c2.top + 36.0f, px + pw, c2.bottom - 12.0f),
                       slots[i].name, slots[i].sub,
                       shown_prof == slots[i].profile,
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
    const bool dash_one_zone = (u.bios_ready && u.caps->wmi_rgb_zone_count <= 1) || (!u.bios_ready && u.has_hid_lamp);
    const int order[4] = {2, 3, 1, 0};
    const wchar_t* znames[4] = {L"Left", L"WASD", L"Center", L"Right"};
    float zw = (bar_x1 - bar_x0 - 18.0f) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        int z = dash_one_zone ? 0 : order[i];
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
    ThermalProfile shown_prof = DisplayedProfile(st);
    float gap = 10.0f;
    float pw = (cw - 32.0f - gap * 3.0f) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        int id = ID_PERF_SLOT_BASE + i;
        float px = x0 + 16.0f + i * (pw + gap);
        c.DrawModeCard(id, MakeRect(px, c1.top + 34.0f, px + pw, c1.top + 88.0f),
                       slots[i].name, slots[i].sub,
                       shown_prof == slots[i].profile,
                       st.hovered_id == id, u.bios_ready,
                       palette::Hex(slots[i].accent_hex));
    }

    std::wstring pfoot = L"Windows Power: " + std::wstring(WinPowerOverlayName(u.win_power)) +
                         L"   \u2022   Fn+P opens quick switcher overlay";
    if (u.bios_ready) {
        pfoot += L"   \u2022   BIOS ";
        pfoot += ThermalPolicyVersionName(u.caps->design.thermal_policy_version);
    }
    c.DrawTextStr(pfoot, MakeRect(x0 + 16.0f, c1.top + 94.0f, x1 - 150.0f, c1.bottom - 5.0f),
                  FontRole::Small, palette::Hex(palette::kTextDim));
    c.DrawButton(ID_BTN_PREVIEW_OSD,
                 MakeRect(x1 - 144.0f, c1.top + 93.0f, x1 - 16.0f, c1.bottom - 6.0f),
                 L"Test Fn+P OSD", false, st.hovered_id == ID_BTN_PREVIEW_OSD, true, false,
                 palette::Hex(palette::kCyan));

    UiRect c2 = MakeRect(x0, 190.0f, x1, 408.0f);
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

    bool can_sw_fan = u.bios_ready && CanSoftwareFanControl(*u.caps);
    c.DrawButton(ID_FAN_AUTO, MakeRect(x0 + 16.0f, c2.top + 32.0f, x0 + 114.0f, c2.top + 60.0f),
                 L"Auto", !u.max_fan_on && !u.manual_fan_active && !u.fan_curve_active,
                 st.hovered_id == ID_FAN_AUTO, u.bios_ready);
    c.DrawButton(ID_FAN_MAX, MakeRect(x0 + 122.0f, c2.top + 32.0f, x0 + 234.0f, c2.top + 60.0f),
                 L"Max Fan", u.max_fan_on,
                 st.hovered_id == ID_FAN_MAX, u.bios_ready && u.caps->max_fan_supported,
                 false, palette::Hex(palette::kAmber));
    c.DrawButton(ID_FAN_CURVE, MakeRect(x0 + 242.0f, c2.top + 32.0f, x0 + 368.0f, c2.top + 60.0f),
                 L"Custom Curve", u.fan_curve_active,
                 st.hovered_id == ID_FAN_CURVE, can_sw_fan,
                 false, palette::Hex(palette::kAccent));

    std::wstring fmeta;
    uint32_t fmeta_col = palette::kTextMuted;
    if (u.fan_curve_active) {
        fmeta = st.cfg.fan_curve_bank.Active().name + L" (" +
                std::to_wstring(u.fan_curve_temp_c) + L"\u00B0C -> " +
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
    } else if (u.caps->fan_table.valid()) {
        fmeta = L"BIOS Table: " +
                std::to_wstring(static_cast<unsigned>(u.caps->fan_table.MinFan0Level()) * 100u) +
                L" - " +
                std::to_wstring(static_cast<unsigned>(u.caps->fan_table.MaxFan0Level()) * 100u) + L" RPM";
    } else {
        fmeta = L"Drag 5 points to customize curve";
    }
    c.DrawTextStr(fmeta, MakeRect(x0 + 374.0f, c2.top + 32.0f, x1 - 16.0f, c2.top + 60.0f),
                  FontRole::Small, palette::Hex(fmeta_col), TextAlign::Trailing);

    // Left 58%: interactive 5-point custom fan curve graph
    float graph_w = std::max(336.0f, (cw - 44.0f) * 0.58f);
    UiRect graph_r = MakeRect(x0 + 16.0f, c2.top + 68.0f, x0 + 16.0f + graph_w, c2.bottom - 10.0f);
    int live_t = (u.fan_curve_active || u.profile_fan_active) ? u.fan_curve_temp_c : u.last_temp_c;
    int live_pct = u.fan_curve_active ? static_cast<int>(u.fan_curve_target_pct) : -1;
    int drag_pt_id = (st.dragging_curve_idx >= 0) ? (ID_CURVE_PT_BASE + st.dragging_curve_idx) : ID_NONE;
    st.curve_plot_rect = c.DrawFanCurveEditor(
        graph_r, st.cfg.fan_curve_points, live_t, live_pct,
        u.fan_curve_active, true, ID_CURVE_PT_BASE, st.hovered_id, drag_pt_id);

    // Right 42%: 4 Multi-Profile Curve Slots + Import / Export / Reset + Fixed Manual slider
    float rx0 = graph_r.right + 12.0f;
    float rw = x1 - 16.0f - rx0;
    const auto& active_prof = st.cfg.fan_curve_bank.Active();

    c.DrawTextStr(L"CURVE PROFILES",
                  MakeRect(rx0, c2.top + 66.0f, rx0 + 104.0f, c2.top + 81.0f),
                  FontRole::Section, palette::Hex(palette::kTextDim));
    c.DrawTextStr(active_prof.name,
                  MakeRect(rx0 + 108.0f, c2.top + 66.0f, x1 - 16.0f, c2.top + 81.0f),
                  FontRole::SmallBold, palette::Hex(palette::kCyan), TextAlign::Trailing);

    float slot_w = (rw - 15.0f) / 4.0f;
    for (size_t i = 0; i < kFanCurveProfileCount; ++i) {
        int id = ID_CURVE_SLOT_BASE + static_cast<int>(i);
        float bx = rx0 + static_cast<float>(i) * (slot_w + 5.0f);
        std::wstring lbl = st.cfg.fan_curve_bank.slots[i].name;
        if (lbl.size() > 8) lbl = lbl.substr(0, 7) + L".";
        c.DrawButton(id, MakeRect(bx, c2.top + 84.0f, bx + slot_w, c2.top + 108.0f),
                     lbl, st.cfg.fan_curve_bank.active_slot == i,
                     st.hovered_id == id, true, false, palette::Hex(palette::kCyan));
    }

    float act_w = (rw - 10.0f) / 3.0f;
    c.DrawButton(ID_CURVE_IMPORT, MakeRect(rx0, c2.top + 114.0f, rx0 + act_w, c2.top + 138.0f),
                 L"Import", false, st.hovered_id == ID_CURVE_IMPORT);
    c.DrawButton(ID_CURVE_EXPORT, MakeRect(rx0 + act_w + 5.0f, c2.top + 114.0f, rx0 + act_w * 2.0f + 5.0f, c2.top + 138.0f),
                 L"Export", false, st.hovered_id == ID_CURVE_EXPORT);
    c.DrawButton(ID_CURVE_RESET, MakeRect(rx0 + (act_w + 5.0f) * 2.0f, c2.top + 114.0f, x1 - 16.0f, c2.top + 138.0f),
                 L"Reset", false, st.hovered_id == ID_CURVE_RESET);

    c.DrawTextStr(L"Fixed Manual",
                  MakeRect(rx0, c2.top + 146.0f, rx0 + 92.0f, c2.top + 162.0f),
                  FontRole::SmallBold,
                  palette::Hex(can_sw_fan ? palette::kTextPrimary : palette::kTextDim));
    std::wstring target_str = L"Inactive";
    if (can_sw_fan) {
        if (u.caps->fan_table.valid()) {
            auto lvls = FanLevelsForPercent(u.caps->fan_table, u.manual_fan_pct);
            if (!lvls.empty()) {
                target_str = std::to_wstring(u.manual_fan_pct) + L"% (" +
                             std::to_wstring(static_cast<unsigned>(lvls[0]) * 100u) + L" RPM)";
            }
        } else {
            target_str = std::to_wstring(u.manual_fan_pct) + L"%";
        }
    }
    c.DrawTextStr(target_str, MakeRect(rx0 + 96.0f, c2.top + 146.0f, x1 - 16.0f, c2.top + 162.0f),
                  FontRole::SmallBold,
                  palette::Hex(u.manual_fan_active ? palette::kAccentGlow : palette::kTextMuted),
                  TextAlign::Trailing);

    c.DrawSlider(ID_SLIDER_FAN, MakeRect(rx0, c2.top + 162.0f, x1 - 16.0f, c2.top + 186.0f),
                 static_cast<float>(u.manual_fan_pct) / 100.0f,
                 st.hovered_id == ID_SLIDER_FAN, st.dragging_slider_id == ID_SLIDER_FAN,
                 can_sw_fan, palette::Hex(palette::kAccent));

    c.DrawTextStr(L"Safety floor: \u226586\u00B0C min 75% \u2022 \u226592\u00B0C 100%",
                  MakeRect(rx0, c2.top + 190.0f, x1 - 16.0f, c2.bottom - 6.0f),
                  FontRole::Small, palette::Hex(palette::kTextDim));

    UiRect c3 = MakeRect(x0, 414.0f, x1, 496.0f);
    c.DrawCard(c3, L"GPU POWER BUDGET (cTGP & DYNAMIC BOOST)");
    bool can_gp = u.bios_ready && u.caps->gpu_power_supported;
    float gw = (cw - 32.0f - 20.0f) / 3.0f;
    const struct { int id; const wchar_t* title; const wchar_t* sub; bool active; } gcards[3] = {
        {ID_GPUPWR_MIN, L"Base TGP", L"Base TGP \u2022 quietest GPU", !u.gpu_power.ctgp && !u.gpu_power.ppab},
        {ID_GPUPWR_MED, L"Medium (cTGP)", L"Custom TGP power limit", u.gpu_power.ctgp && !u.gpu_power.ppab},
        {ID_GPUPWR_MAX, L"Maximum (+PPAB)", L"cTGP + NVIDIA Dynamic Boost", u.gpu_power.ctgp && u.gpu_power.ppab},
    };
    for (int i = 0; i < 3; ++i) {
        float gx = x0 + 16.0f + i * (gw + 10.0f);
        c.DrawModeCard(gcards[i].id, MakeRect(gx, c3.top + 30.0f, gx + gw, c3.bottom - 8.0f),
                       gcards[i].title, gcards[i].sub, can_gp && gcards[i].active,
                       st.hovered_id == gcards[i].id, can_gp);
    }

    UiRect c4 = MakeRect(x0, 502.0f, x1, 576.0f);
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
        } else if (u.caps->design.valid && u.caps->design.shipping_adapter_watts > 0) {
            prow += L"PSU Design: " + std::to_wstring(u.caps->design.shipping_adapter_watts) + L"W";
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
    bool can_unl = u.bios_ready && u.caps->design.extreme_mode_supported;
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
    if (u.bios_ready) kb_badge = KeyboardLightingTypeName(u.caps->kb_type);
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

    uint8_t vis_zones = (!u.bios_ready)
                            ? (u.has_hid_lamp ? 1u : 4u)
                            : (u.caps->wmi_rgb_zone_count <= 1 ? 1u : 4u);
    c.DrawKeyboardVisualizer(
        MakeRect(x0 + 16.0f, c1.top + 36.0f, x1 - 16.0f, c1.bottom - 14.0f),
        st.displayed_colors,
        u.backlight.enabled,
        vis_zones,
        ID_KB_ZONE_BASE,
        st.hovered_id,
        true);

    UiRect c2 = MakeRect(x0, 264.0f, x1, 358.0f);
    c.DrawCard(c2);

    bool one_zone = (vis_zones == 1);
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


void RenderPagePerfPower(AppState& st, float x0, float x1) {
    auto& c = st.canvas;
    const auto& u = st.ui;
    float cw = x1 - x0;

    // Card 1: BIOS CPU Power Limits (PL1 / PL2 / PL4 / IccMax in clean 2x2 grid)
    UiRect c1 = MakeRect(x0, 62.0f, x1, 256.0f);
    c.DrawCard(c1, L"BIOS CPU POWER LIMITS");

    std::wstring pwr_fmt = u.bios_ready
                               ? (u.caps->design.two_byte_power_limit_supported ? L"2-Byte BIOS (0x37)" : L"1-Byte BIOS (0x29)")
                               : L"Admin required";
    if (u.bios_ready && u.power_diag.has_power_data && u.power_diag.pl4_watts > 0) {
        pwr_fmt += L"  \u2022  Live PL4: " + std::to_wstring(u.power_diag.pl4_watts) + L" W";
    }
    c.DrawTextStr(pwr_fmt, MakeRect(x0 + 220.0f, c1.top + 10.0f, x1 - 16.0f, c1.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(u.bios_ready ? palette::kCyan : palette::kTextDim),
                  TextAlign::Trailing);

    uint16_t psu = u.caps->design.shipping_adapter_watts;
    bool two_b = u.caps->design.two_byte_power_limit_supported;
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
                      MakeRect(sx, ry, sx + col_w * 0.50f, ry + 18.0f),
                      FontRole::BodyBold,
                      palette::Hex(u.bios_ready ? palette::kTextPrimary : palette::kTextMuted));
        std::wstring vstr = std::to_wstring(sliders[i].val) + sliders[i].unit +
                            L" (" + std::to_wstring(sliders[i].min_v) + L"-" + std::to_wstring(sliders[i].max_v) + L")";
        c.DrawTextStr(vstr, MakeRect(sx + col_w * 0.50f + 4.0f, ry, sx + col_w, ry + 18.0f),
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
    if (u.bios_ready && u.caps->load_line_supported) {
        uint8_t cur_ll = (u.current_load_line > 0) ? u.current_load_line : u.caps->design.default_load_line;
        c.DrawTextStr(L"CPU LLC:", MakeRect(x0 + 16.0f, c1.bottom - 39.0f, x0 + 76.0f, c1.bottom - 11.0f),
                      FontRole::SmallBold, palette::Hex(palette::kTextPrimary));
        c.DrawButton(ID_BTN_LLC_DEC, MakeRect(x0 + 76.0f, c1.bottom - 38.0f, x0 + 106.0f, c1.bottom - 12.0f),
                     L"-", false, st.hovered_id == ID_BTN_LLC_DEC, cur_ll > 1);
        std::wstring ll_txt = L"Lvl " + std::to_wstring(cur_ll) + L" / " +
                              std::to_wstring(u.caps->design.load_line_levels) + L" (def " +
                              std::to_wstring(u.caps->design.default_load_line) + L")";
        c.DrawTextStr(ll_txt, MakeRect(x0 + 110.0f, c1.bottom - 39.0f, x0 + 236.0f, c1.bottom - 11.0f),
                      FontRole::SmallBold, palette::Hex(palette::kCyan), TextAlign::Center);
        c.DrawButton(ID_BTN_LLC_INC, MakeRect(x0 + 240.0f, c1.bottom - 38.0f, x0 + 270.0f, c1.bottom - 12.0f),
                     L"+", false, st.hovered_id == ID_BTN_LLC_INC, cur_ll < u.caps->design.load_line_levels);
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
                  MakeRect(x0 + 16.0f, gy, x0 + 16.0f + col_w * 0.56f, gy + 18.0f),
                  FontRole::BodyBold,
                  palette::Hex(st.cfg.adaptive_power.enabled ? palette::kTextPrimary : palette::kTextDim));
    c.DrawTextStr(std::to_wstring(st.cfg.adaptive_power.unleashed_surface_temp_c) + L"\u00B0C (42-54)",
                  MakeRect(x0 + 16.0f + col_w * 0.56f + 4.0f, gy, x0 + 16.0f + col_w, gy + 18.0f),
                  FontRole::SmallBold, palette::Hex(palette::kAmber), TextAlign::Trailing);
    c.DrawSlider(ID_SLIDER_SURF_TEMP,
                 MakeRect(x0 + 16.0f, gy + 18.0f, x0 + 16.0f + col_w, gy + 44.0f),
                 surf_frac, st.hovered_id == ID_SLIDER_SURF_TEMP,
                 st.dragging_slider_id == ID_SLIDER_SURF_TEMP,
                 st.cfg.adaptive_power.enabled, palette::Hex(palette::kAmber));

    float bx = x0 + 16.0f + col_w + 18.0f;
    float drain_frac = static_cast<float>(std::clamp<int>(st.cfg.adaptive_power.max_battery_drain_pct, 10, 40) - 10) / 30.0f;
    c.DrawTextStr(L"Max Battery Drain (AC)",
                  MakeRect(bx, gy, bx + col_w * 0.56f, gy + 18.0f),
                  FontRole::BodyBold,
                  palette::Hex(st.cfg.adaptive_power.enabled ? palette::kTextPrimary : palette::kTextDim));
    c.DrawTextStr(std::to_wstring(st.cfg.adaptive_power.max_battery_drain_pct) + L"% (floor " +
                      std::to_wstring(100 - st.cfg.adaptive_power.max_battery_drain_pct) + L"%)",
                  MakeRect(bx + col_w * 0.56f + 4.0f, gy, bx + col_w, gy + 18.0f),
                  FontRole::SmallBold, palette::Hex(palette::kCyan), TextAlign::Trailing);
    c.DrawSlider(ID_SLIDER_BATT_DRAIN,
                 MakeRect(bx, gy + 18.0f, bx + col_w, gy + 44.0f),
                 drain_frac, st.hovered_id == ID_SLIDER_BATT_DRAIN,
                 st.dragging_slider_id == ID_SLIDER_BATT_DRAIN,
                 st.cfg.adaptive_power.enabled, palette::Hex(palette::kCyan));

    // Card 3: CleanCreek Reverse-Fan Dust Cleaning
    UiRect c2 = MakeRect(x0, 414.0f, x1, 582.0f);
    c.DrawCard(c2, L"CLEANCREEK REVERSE-FAN CLEANING");

    bool cc_sup = u.bios_ready && (u.caps->clean_creek_supported || u.caps->legacy_clean_creek_supported);
    std::wstring cc_badge;
    uint32_t cc_col = palette::kTextDim;
    if (u.clean_creek_running) {
        cc_badge = L"Running (" + std::to_wstring(u.clean_creek_remaining_sec) + L"s left)";
        cc_col = palette::kAmber;
    } else if (!u.bios_ready) {
        cc_badge = L"Admin required";
    } else if (u.caps->clean_creek_supported) {
        cc_badge = L"Supported (Modern Reverse-Fan)";
        cc_col = palette::kGreen;
    } else if (u.caps->legacy_clean_creek_supported) {
        cc_badge = L"Supported (Legacy BIOS)";
        cc_col = palette::kGreen;
    } else {
        cc_badge = L"Not Supported by BIOS";
    }
    c.DrawTextStr(cc_badge, MakeRect(x0 + 260.0f, c2.top + 10.0f, x1 - 16.0f, c2.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(cc_col), TextAlign::Trailing);

    int cpu_t = u.tel.cpu_temp_c;
    int gpu_t = u.tel.nv.available ? u.tel.nv.temp_c : -1;
    int ir_t = ActiveIrTempC(*u.caps, u.bios_sensors);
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


}  // namespace badomen::gui
