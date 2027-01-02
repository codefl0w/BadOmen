#include "gui/gui_state.h"

namespace badomen::gui {

void UpdateTrayTooltip(AppState& st) {
    if (!st.tray_registered || !st.hwnd) return;

    std::wstring tip = L"BadOmen";
    int ir_c = ActiveIrTempC(*st.ui.caps, st.ui.bios_sensors);
    if (st.ui.tel.nv.available && st.ui.tel.nv.temp_c > 0) {
        tip += L" \u2022 GPU " + std::to_wstring(st.ui.tel.nv.temp_c) + L"\u00B0C";
    } else if (ir_c > 0) {
        tip += L" \u2022 IR " + std::to_wstring(ir_c) + L"\u00B0C";
    }
    if (st.anim_cfg.effect != RgbEffect::Static && st.ui.backlight.enabled) {
        tip += L" \u2022 " + std::wstring(RgbEffectName(st.anim_cfg.effect));
    } else {
        tip += L" \u2022 " + std::wstring(ThermalProfileName(DisplayedProfile(st)));
    }

    if (tip == st.last_tray_tip) return;
    st.last_tray_tip = tip;

    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = st.hwnd;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_TIP;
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
    st.canvas.ReleaseResources();
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
}

void ShowFromTray(AppState& st) {
    SyncSnapshotFromWorker(st);
    st.ui_visible.store(true, std::memory_order_relaxed);
    EnqueueCmd(st, {HwCmdKind::WakeTelemetry}, true);
    if (IsIconic(st.hwnd)) ShowWindow(st.hwnd, SW_RESTORE);
    else ShowWindow(st.hwnd, SW_SHOW);

    HWND fg = GetForegroundWindow();
    if (fg && fg != st.hwnd) {
        DWORD fg_tid = GetWindowThreadProcessId(fg, nullptr);
        DWORD cur_tid = GetCurrentThreadId();
        if (fg_tid != 0 && fg_tid != cur_tid) {
            BOOL attached = AttachThreadInput(fg_tid, cur_tid, TRUE);
            BringWindowToTop(st.hwnd);
            SetForegroundWindow(st.hwnd);
            if (attached) AttachThreadInput(fg_tid, cur_tid, FALSE);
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

    ThermalProfile cur_prof = DisplayedProfile(st);
    float gap = 10.0f;
    float tw = (W - 32.0f - gap * 3.0f) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        float tx = 16.0f + i * (tw + gap);
        int id = ID_OSD_SLOT_BASE + i;
        bool is_sel = (i == sel);
        bool is_cur = (slots[i].profile == cur_prof);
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
    if (!st.osd_visible && !st.osd_canvas_ready) return;
    st.osd_visible = false;
    st.osd_dirty = false;
    st.osd_hovered_id = ID_NONE;
    st.osd_tracking_mouse = false;
    if (st.hwnd) KillTimer(st.hwnd, kTimerOsdTick);
    if (st.osd_hwnd) ShowWindow(st.osd_hwnd, SW_HIDE);
    st.osd_canvas.ReleaseResources();
    st.osd_canvas_ready = false;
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
        case WM_DPICHANGED: {
            if (st) {
                UINT new_dpi = HIWORD(wp);
                if (new_dpi > 0) st->osd_dpi = new_dpi;
                auto* rc = reinterpret_cast<const RECT*>(lp);
                SetWindowPos(hwnd, nullptr, rc->left, rc->top,
                             rc->right - rc->left, rc->bottom - rc->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
                st->osd_canvas.Resize(static_cast<UINT>(rc->right - rc->left),
                                      static_cast<UINT>(rc->bottom - rc->top));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (st && st->osd_visible) {
                if (!st->osd_tracking_mouse) {
                    TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                    TrackMouseEvent(&tme);
                    st->osd_tracking_mouse = true;
                }
                UINT d = (st->osd_dpi > 0) ? st->osd_dpi : 96u;
                float dx = static_cast<float>(GET_X_LPARAM(lp)) * 96.0f / static_cast<float>(d);
                float dy = static_cast<float>(GET_Y_LPARAM(lp)) * 96.0f / static_cast<float>(d);
                int hit = st->osd_canvas.HitTest(dx, dy);
                if (hit != st->osd_hovered_id) {
                    st->osd_hovered_id = hit;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }
        case WM_MOUSELEAVE: {
            if (st) {
                st->osd_tracking_mouse = false;
                if (st->osd_hovered_id != ID_NONE) {
                    st->osd_hovered_id = ID_NONE;
                    if (st->osd_visible) InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }
        case WM_SETCURSOR: {
            if (st && LOWORD(lp) == HTCLIENT) {
                HCURSOR cur = (st->osd_hovered_id != ID_NONE) ? st->cur_hand : st->cur_arrow;
                if (!cur) cur = LoadCursorW(nullptr, st->osd_hovered_id != ID_NONE ? IDC_HAND : IDC_ARROW);
                SetCursor(cur);
                return TRUE;
            }
            break;
        }
        case WM_LBUTTONDOWN: {
            if (st && st->osd_visible) {
                UINT d = (st->osd_dpi > 0) ? st->osd_dpi : 96u;
                float dx = static_cast<float>(GET_X_LPARAM(lp)) * 96.0f / static_cast<float>(d);
                float dy = static_cast<float>(GET_Y_LPARAM(lp)) * 96.0f / static_cast<float>(d);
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
    SyncSnapshotFromWorker(st);
    EnsureOsdWindow(st);
    if (!st.osd_hwnd) return;

    auto slots = GetProfileSlots(st.ui);
    if (!st.osd_visible) {
        ThermalProfile cur_prof = DisplayedProfile(st);
        int cur_idx = 1;
        for (int i = 0; i < 4; ++i) {
            if (slots[i].profile == cur_prof) { cur_idx = i; break; }
        }
        st.osd_selected_idx = cur_idx;
        st.osd_dirty = false;
        st.osd_hovered_id = ID_NONE;
        st.osd_tracking_mouse = false;
        st.osd_duration_ms = kOsdFirstShowMs;
        st.osd_deadline_ms = GetTickCount64() + st.osd_duration_ms;

        RECT wa{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        UINT od = GetDpiForWindow(st.osd_hwnd);
        st.osd_dpi = (od > 0) ? od : ((st.dpi > 0) ? st.dpi : 96u);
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
    if (!st.hud_visible && !st.hud_canvas_ready) return;
    st.hud_visible = false;
    if (st.hud_hwnd) ShowWindow(st.hud_hwnd, SW_HIDE);
    st.hud_canvas.ReleaseResources();
    st.hud_canvas_ready = false;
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
    UINT hd = GetDpiForWindow(st.hud_hwnd);
    st.hud_dpi = (hd > 0) ? hd : ((st.dpi > 0) ? st.dpi : 96u);
    int w_px = MulDiv(static_cast<int>(W), static_cast<int>(st.hud_dpi), 96);
    int h_px = MulDiv(static_cast<int>(H), static_cast<int>(st.hud_dpi), 96);
    int pad_px = MulDiv(14, static_cast<int>(st.hud_dpi), 96);

    uint8_t corner = std::clamp<uint8_t>(st.cfg.vitals_hud_corner, 0, 3);
    int x_px = (corner == 0 || corner == 2) ? (wa.left + pad_px) : (wa.right - w_px - pad_px);
    int y_px = (corner == 0 || corner == 1) ? (wa.top + pad_px) : (wa.bottom - h_px - pad_px);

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

    int cpu_i = static_cast<int>(std::round(std::max(0.0, u.tel.cpu_usage_pct)));
    std::wstring cval = std::to_wstring(cpu_i) + L"%";
    if (show_cpu_t) cval += L" " + std::to_wstring(u.tel.cpu_temp_c) + L"\u00B0C";
    draw_metric(L"CPU", cval,
                show_cpu_t ? palette::FromRgb(TemperatureToColor(u.tel.cpu_temp_c)) : palette::Hex(palette::kCyan),
                show_cpu_t ? 100.0f : 66.0f);

    int ir_c = ActiveIrTempC(*u.caps, u.bios_sensors);
    if (u.tel.nv.available && u.tel.nv.temp_c > 0) {
        std::wstring gval = std::to_wstring(u.tel.nv.temp_c) + L"\u00B0C";
        if (u.tel.nv.power_watts >= 1.0) {
            gval += L" " + std::to_wstring(static_cast<int>(std::round(u.tel.nv.power_watts))) + L"W";
        }
        draw_metric(L"GPU", gval, palette::FromRgb(TemperatureToColor(u.tel.nv.temp_c)), 104.0f);
    } else if (ir_c > 0) {
        draw_metric(L"SYS", std::to_wstring(ir_c) + L"\u00B0C",
                    palette::FromRgb(TemperatureToColor(ir_c)), 104.0f);
    } else {
        draw_metric(L"GPU", L"Idle", palette::Hex(palette::kTextMuted), 104.0f);
    }

    draw_metric(L"RAM", std::to_wstring(u.tel.ram_load_pct) + L"%", palette::Hex(0xC084FC), 68.0f);

    if (show_fan) {
        UiColor fcol = u.max_fan_on ? palette::Hex(palette::kAccentGlow)
                                    : (u.fan_curve_active ? palette::Hex(palette::kAmber)
                                                          : palette::Hex(palette::kGreen));
        draw_metric(L"FAN", std::to_wstring(max_rpm), fcol, 78.0f);
    }

    // Active profile pill badge on right edge
    const wchar_t* ptag = L"BAL";
    UiColor pcol = palette::Hex(palette::kCyan);
    switch (DisplayedProfile(st)) {
        case ThermalProfile::Eco:         ptag = L"ECO";   pcol = palette::Hex(palette::kGreen); break;
        case ThermalProfile::Cool:        ptag = L"COOL";  pcol = palette::Hex(palette::kCyan); break;
        case ThermalProfile::Quiet:       ptag = L"QUIET"; pcol = palette::Hex(palette::kCyan); break;
        case ThermalProfile::Performance: ptag = L"PERF";  pcol = palette::Hex(palette::kAmber); break;
        case ThermalProfile::Unleashed:   ptag = L"UNL";   pcol = palette::Hex(palette::kAccentGlow); break;
        default: break;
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
    SyncSnapshotFromWorker(st);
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
    ThermalProfile cur_prof = DisplayedProfile(st);
    for (int i = 0; i < 4; ++i) {
        UINT flags = MF_STRING | (st.ui.bios_ready ? 0u : MF_GRAYED) |
                     (cur_prof == slots[i].profile ? MF_CHECKED : 0u);
        AppendMenuW(sub_perf, flags, IDM_TRAY_PERF_SLOT_BASE + static_cast<UINT>(i), slots[i].name);
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub_perf), L"Performance Profile");

    const bool can_sw_fan = st.ui.bios_ready && CanSoftwareFanControl(*st.ui.caps);
    HMENU sub_fan = CreatePopupMenu();
    AppendMenuW(sub_fan, MF_STRING | (st.ui.bios_ready ? 0u : MF_GRAYED) |
                             (!st.ui.max_fan_on && !st.ui.manual_fan_active && !st.ui.fan_curve_active ? MF_CHECKED : 0u),
                IDM_TRAY_FAN_AUTO, L"Auto");
    AppendMenuW(sub_fan, MF_STRING | ((st.ui.bios_ready && st.ui.caps->max_fan_supported) ? 0u : MF_GRAYED) |
                             (st.ui.max_fan_on ? MF_CHECKED : 0u),
                IDM_TRAY_FAN_MAX, L"Max Fan");
    AppendMenuW(sub_fan, MF_STRING | (can_sw_fan ? 0u : MF_GRAYED) |
                             (st.ui.fan_curve_active ? MF_CHECKED : 0u),
                IDM_TRAY_FAN_CURVE, L"Custom Fan Curve");
    AppendMenuW(sub_fan, MF_SEPARATOR, 0, nullptr);
    for (size_t i = 0; i < kFanCurveProfileCount; ++i) {
        UINT flags = MF_STRING | (can_sw_fan ? 0u : MF_GRAYED) |
                     ((st.ui.fan_curve_active && st.cfg.fan_curve_bank.active_slot == i) ? MF_CHECKED : 0u);
        std::wstring lbl = L"Curve: " + st.cfg.fan_curve_bank.slots[i].name;
        AppendMenuW(sub_fan, flags, IDM_TRAY_FAN_SLOT_BASE + static_cast<UINT>(i), lbl.c_str());
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub_fan), L"Fan Mode");

    HMENU sub_rgb = CreatePopupMenu();
    for (int i = 0; i < 9; ++i) {
        RgbEffect eff = static_cast<RgbEffect>(i);
        UINT flags = MF_STRING | (st.anim_cfg.effect == eff ? MF_CHECKED : 0u);
        AppendMenuW(sub_rgb, flags, IDM_TRAY_RGB_ANIM_BASE + static_cast<UINT>(i), RgbEffectName(eff));
    }
    AppendMenuW(sub_rgb, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(sub_rgb, MF_STRING | (st.ui.backlight.enabled ? MF_CHECKED : 0u),
                IDM_TRAY_RGB_BL_OFF, L"Backlight Enabled");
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
    } else if (cmd >= IDM_TRAY_FAN_SLOT_BASE && cmd < IDM_TRAY_FAN_SLOT_BASE + kFanCurveProfileCount) {
        SelectFanCurveSlot(st, static_cast<uint8_t>(cmd - IDM_TRAY_FAN_SLOT_BASE), true);
    } else if (cmd == IDM_TRAY_RGB_BL_OFF) {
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


}  // namespace badomen::gui
