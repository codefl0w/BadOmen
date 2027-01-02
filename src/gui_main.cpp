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

#include "gui/gui_state.h"

namespace badomen::gui {

void StopWorkers(AppState& st) {
    st.stop_workers.store(true, std::memory_order_release);
    st.cmd_cv.notify_all();
    if (st.hw_thread.joinable()) st.hw_thread.join();
    if (st.ev_thread.joinable()) st.ev_thread.join();
}

void QuitApp(AppState& st) {
    st.really_quitting = true;
    st.post_hwnd.store(nullptr, std::memory_order_release);
    StopWorkers(st);
    {
        std::lock_guard<std::mutex> lk(st.snap_mtx);
        st.cfg.gpu_tuning.eco_fps_cap_active = st.shared_snap.nvapi_eco_cap_active;
        st.cfg.gpu_tuning.saved_pre_eco_fps = st.shared_snap.nvapi_saved_pre_eco_fps;
    }
    PersistConfig(st);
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
    UnregisterTrayIcon(st);
    if (st.hwnd) {
        KillTimer(st.hwnd, kTimerOsdTick);
        DestroyWindow(st.hwnd);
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
            st->post_hwnd.store(hwnd, std::memory_order_release);
            UINT d = GetDpiForWindow(hwnd);
            st->dpi = (d > 0) ? d : 96u;
            st->cur_arrow = LoadCursorW(nullptr, IDC_ARROW);
            st->cur_hand = LoadCursorW(nullptr, IDC_HAND);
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

            // Launch dedicated non-blocking background workers with an immutable config copy
            // so worker threads never race on st->cfg.
            st->hw_thread = std::thread(
                HardwareWorkerMain, st, st->cfg, st->config_loaded, st->start_in_tray, st->start_on_boot);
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
                UINT d = (st->dpi > 0) ? st->dpi : 96u;
                RECT mr{0, 0, MulDiv(940, static_cast<int>(d), 96), MulDiv(616, static_cast<int>(d), 96)};
                DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
                DWORD ex_style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
                AdjustWindowRectExForDpi(&mr, style, FALSE, ex_style, d);
                mmi->ptMinTrackSize.x = mr.right - mr.left;
                mmi->ptMinTrackSize.y = mr.bottom - mr.top;
            }
            return 0;
        }

        case WM_DPICHANGED: {
            if (st) {
                UINT new_dpi = HIWORD(wp);
                if (new_dpi > 0) st->dpi = new_dpi;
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
                HCURSOR cur = interactive ? st->cur_hand : st->cur_arrow;
                if (!cur) cur = LoadCursorW(nullptr, interactive ? IDC_HAND : IDC_ARROW);
                SetCursor(cur);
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
                int cidx = st->dragging_curve_idx;
                int sid = st->dragging_slider_id;
                st->dragging_slider_id = ID_NONE;
                st->dragging_curve_idx = -1;
                if (cidx >= 0) {
                    DispatchFanCurvePoints(*st, true);
                } else if (sid == ID_SLIDER_PL1 || sid == ID_SLIDER_PL2 ||
                           sid == ID_SLIDER_PL4 || sid == ID_SLIDER_ICC ||
                           sid == ID_SLIDER_GPU_CORE || sid == ID_SLIDER_GPU_MEM ||
                           sid == ID_SLIDER_SPEED) {
                    PersistConfig(*st);
                } else if (sid == ID_SLIDER_SURF_TEMP || sid == ID_SLIDER_BATT_DRAIN) {
                    PersistConfig(*st);
                    HwCmd c{};
                    c.kind = HwCmdKind::UpdateAdaptivePowerConfig;
                    c.adaptive_power = st->cfg.adaptive_power;
                    EnqueueCmd(*st, std::move(c), true);
                } else if (sid == ID_SLIDER_FAN || sid == ID_SLIDER_BRIGHT ||
                           sid == ID_SLIDER_MON_BRIGHT || sid == ID_SLIDER_MON_CONTRAST) {
                    // Revert uncommitted hardware-slider preview to latest worker state.
                    SyncSnapshotFromWorker(*st);
                }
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
                SyncSnapshotFromWorker(*st);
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
                }
                SyncSnapshotFromWorker(*st);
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
                    if (!ExitWindowsEx(EWX_REBOOT | EWX_FORCEIFHUNG,
                                       SHTDN_REASON_MAJOR_HARDWARE | SHTDN_REASON_MINOR_RECONFIG)) {
                        MessageBoxW(hwnd,
                                    L"Automatic reboot failed. Please restart Windows manually to apply the BIOS GPU mode.",
                                    L"Reboot Required", MB_OK | MB_ICONWARNING);
                    }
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
                st->post_hwnd.store(nullptr, std::memory_order_release);
                StopWorkers(*st);
                {
                    std::lock_guard<std::mutex> lk(st->snap_mtx);
                    st->cfg.gpu_tuning.eco_fps_cap_active = st->shared_snap.nvapi_eco_cap_active;
                    st->cfg.gpu_tuning.saved_pre_eco_fps = st->shared_snap.nvapi_saved_pre_eco_fps;
                }
                PersistConfig(*st);
                UnregisterTrayIcon(*st);
            }
            return 0;
        }

        case WM_DESTROY: {
            if (st) {
                st->post_hwnd.store(nullptr, std::memory_order_release);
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
                st->osd_canvas.ReleaseResources();
                st->hud_canvas.ReleaseResources();
                st->canvas.ReleaseResources();
            }
            PostQuitMessage(0);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace badomen::gui

using namespace badomen;
using namespace badomen::gui;

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, PWSTR cmdline, int show_cmd) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    std::wstring args = cmdline ? cmdline : L"";
    bool start_tray = (args.find(L"--tray") != std::wstring::npos ||
                       args.find(L"--minimized") != std::wstring::npos);
    bool start_boot = (args.find(L"--boot") != std::wstring::npos);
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
    state->start_on_boot = start_boot;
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

    // Defer GDI+ startup when launching silently in tray so resident Private Working Set stays <1 MB.
    bool hide_on_start = start_tray || state->cfg.start_minimized;
    if (!hide_on_start && !state->canvas.Initialize()) {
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
