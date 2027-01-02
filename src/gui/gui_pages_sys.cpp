#include "gui/gui_state.h"

namespace badomen::gui {

void RenderPageDevice(AppState& st, float x0, float x1) {
    auto& c = st.canvas;
    const auto& u = st.ui;
    float cw = x1 - x0;

    UiRect c1 = MakeRect(x0, 62.0f, x1, 168.0f);
    c.DrawCard(c1, L"PROCESSOR (CPU)");
    std::wstring cpu_load = L"Live Load: " + FormatFloat1(std::max(0.0, u.tel.cpu_usage_pct)) + L"%";
    c.DrawTextStr(cpu_load, MakeRect(x1 - 180.0f, c1.top + 10.0f, x1 - 16.0f, c1.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(palette::kCyan), TextAlign::Trailing);

    std::wstring cpu_title = u.sys_info->cpu_name.empty() ? L"Detecting processor..." : u.sys_info->cpu_name;
    c.DrawTextStr(cpu_title, MakeRect(x0 + 16.0f, c1.top + 32.0f, x1 - 16.0f, c1.top + 56.0f),
                  FontRole::BodyBold, palette::Hex(palette::kTextPrimary));

    const struct { const wchar_t* k; std::wstring v; } cpu_pills[4] = {
        {L"CORES / THREADS", std::to_wstring(u.sys_info->cpu_cores) + L"C / " + std::to_wstring(u.sys_info->cpu_threads) + L"T"},
        {L"BASE CLOCK", u.sys_info->cpu_max_mhz > 0 ? (FormatFloat1(u.sys_info->cpu_max_mhz / 1000.0) + L" GHz") : L"-"},
        {L"L2 CACHE", u.sys_info->cpu_l2_kb >= 1024 ? (std::to_wstring(u.sys_info->cpu_l2_kb / 1024) + L" MB") : (std::to_wstring(u.sys_info->cpu_l2_kb) + L" KB")},
        {L"L3 CACHE", u.sys_info->cpu_l3_kb >= 1024 ? (std::to_wstring(u.sys_info->cpu_l3_kb / 1024) + L" MB") : (std::to_wstring(u.sys_info->cpu_l3_kb) + L" KB")},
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
    for (const auto& ga : u.sys_info->gpu_adapters) {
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
            if (u.bios_ready && u.caps->gpu_switcher_supported) {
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
        c.DrawTextStr(rows[i].name, MakeRect(rr.left + 24.0f, rr.top + 4.0f, rr.right - 238.0f, rr.top + 22.0f),
                      FontRole::SmallBold, palette::Hex(palette::kTextPrimary));
        c.DrawTextStr(rows[i].badge, MakeRect(rr.right - 234.0f, rr.top + 4.0f, rr.right - 10.0f, rr.top + 22.0f),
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
    for (const auto& m : u.sys_info->memory_modules) total_dimm_gb += m.capacity_mb / 1024ULL;
    std::wstring ram_hdr = (total_dimm_gb > 0 ? std::to_wstring(total_dimm_gb) + L" GB " : L"");
    if (!u.sys_info->memory_modules.empty()) {
        ram_hdr += u.sys_info->memory_modules[0].memory_type;
        if (u.sys_info->memory_modules[0].speed_mhz > 0) {
            ram_hdr += L" @ " + std::to_wstring(u.sys_info->memory_modules[0].speed_mhz) + L" MT/s";
        }
        ram_hdr += L" \u2022 ";
    }
    ram_hdr += std::to_wstring(u.tel.ram_load_pct) + L"% Used (" +
               FormatFloat1(static_cast<double>(u.tel.ram_used_mb) / 1024.0) + L" / " +
               FormatFloat1(static_cast<double>(u.tel.ram_total_mb) / 1024.0) + L" GB)";
    if (u.caps->memory_xmp.valid) {
        ram_hdr += u.caps->memory_xmp.hp_certified ? L" \u2022 XMP Certified" : L" \u2022 XMP";
        if (!u.caps->memory_xmp.speeds_mhz.empty()) {
            ram_hdr += L" (" + std::to_wstring(u.caps->memory_xmp.speeds_mhz.back()) + L" MHz)";
        }
    }
    c.DrawTextStr(ram_hdr, MakeRect(x0 + 130.0f, c3.top + 10.0f, x1 - 16.0f, c3.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(0xA855F7), TextAlign::Trailing);

    size_t dimms = std::min<size_t>(u.sys_info->memory_modules.size(), 4);
    if (dimms > 0) {
        size_t cols = (dimms > 2) ? 2 : dimms;
        float dw = (cw - 32.0f - (cols > 1 ? 10.0f : 0.0f)) / static_cast<float>(cols);
        float dh = (dimms > 2) ? 31.0f : 62.0f;
        for (size_t i = 0; i < dimms; ++i) {
            const auto& m = u.sys_info->memory_modules[i];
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

    size_t drv_n = std::min<size_t>(u.sys_info->storage_drives.size(), 3);
    for (size_t i = 0; i < drv_n; ++i) {
        const auto& d = u.sys_info->storage_drives[i];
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
    std::wstring os_line = u.sys_info->os_caption;
    if (!u.sys_info->os_build.empty()) os_line += L" (" + u.sys_info->os_build + L")";
    std::wstring bios_line = u.sys_info->bios_version + L" \u2022 Board " + u.sys_info->baseboard_product;
    if (u.caps->design.valid && u.caps->design.shipping_adapter_watts > 0) {
        bios_line += L" \u2022 " + std::to_wstring(u.caps->design.shipping_adapter_watts) + L"W";
    }
    std::wstring pwr_line = L"Up " + FormatUptime();
    if (u.tel.battery_pct >= 0) {
        pwr_line += L" \u2022 " + std::wstring(u.tel.on_ac_power ? L"AC " : L"Bat ") +
                    std::to_wstring(u.tel.battery_pct) + L"%";
    }
    draw_pr(c4r.top + 34.0f, L"Model", u.sys_info->model);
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
    else if (!u.caps->gpu_switcher_supported) cur_gpu += L"Not supported";
    else cur_gpu += GpuModeName(u.current_gpu_mode);
    c.DrawTextStr(cur_gpu, MakeRect(x1 - 240.0f, c1.top + 10.0f, x1 - 16.0f, c1.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(palette::kCyan), TextAlign::Trailing);

    std::wstring gpus_str = L"Active Adapters: ";
    if (u.sys_info->gpus.empty()) gpus_str += L"(detecting...)";
    else {
        for (size_t i = 0; i < u.sys_info->gpus.size(); ++i) {
            if (i > 0) gpus_str += L"  +  ";
            gpus_str += u.sys_info->gpus[i];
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
        bool sup = u.bios_ready && IsGpuModeSupported(u.caps->gpu_support_mask, gmodes[i].mode);
        float gx = x0 + 16.0f + i * (gw + 10.0f);
        c.DrawModeCard(gmodes[i].id, MakeRect(gx, c1.top + 54.0f, gx + gw, c1.top + 116.0f),
                       gmodes[i].title, gmodes[i].sub,
                       st.selected_gpu_mode == gmodes[i].mode,
                       st.hovered_id == gmodes[i].id, sup);
    }

    c.DrawTextStr(L"Switching the hardware MUX requires a reboot to take effect.",
                  MakeRect(x0 + 16.0f, c1.bottom - 42.0f, x1 - 204.0f, c1.bottom - 12.0f),
                  FontRole::Small, palette::Hex(palette::kTextDim));
    bool can_apply_gpu = u.bios_ready && u.caps->gpu_switcher_supported &&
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

    c.DrawTextStr(L"Core Clock Offset", MakeRect(x0 + 16.0f, sy, x0 + 16.0f + half_w * 0.48f, sy + 18.0f),
                  FontRole::BodyBold, palette::Hex(has_nv ? palette::kTextPrimary : palette::kTextDim));
    c.DrawTextStr(cbuf, MakeRect(x0 + 16.0f + half_w * 0.50f, sy, x0 + 16.0f + half_w, sy + 18.0f),
                  FontRole::SmallBold, palette::Hex(palette::kCyan), TextAlign::Trailing);
    float cfrac = static_cast<float>(std::clamp(st.cfg.gpu_tuning.core_offset_mhz, -200, 250) + 200) / 450.0f;
    c.DrawSlider(ID_SLIDER_GPU_CORE, MakeRect(x0 + 16.0f, sy + 18.0f, x0 + 16.0f + half_w, sy + 44.0f),
                 cfrac, st.hovered_id == ID_SLIDER_GPU_CORE, st.dragging_slider_id == ID_SLIDER_GPU_CORE,
                 has_nv, palette::Hex(palette::kCyan));

    float mx = x0 + 16.0f + half_w + 18.0f;
    c.DrawTextStr(L"Memory Clock Offset", MakeRect(mx, sy, mx + half_w * 0.48f, sy + 18.0f),
                  FontRole::BodyBold, palette::Hex(has_nv ? palette::kTextPrimary : palette::kTextDim));
    c.DrawTextStr(mbuf, MakeRect(mx + half_w * 0.50f, sy, mx + half_w, sy + 18.0f),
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
    std::wstring mux_s = u.bios_ready ? FormatGpuSupportMask(u.caps->gpu_support_mask) : L"(Admin req.)";
    std::wstring fan_s = u.bios_ready
                             ? (std::to_wstring(u.caps->fan_count) + L" fans" +
                                (u.caps->desktop_sw_fan_supported ? L" (Desktop 0x32)" : L"") +
                                (u.caps->clean_creek_supported ? L" + CleanCreek" : L""))
                             : L"(Admin req.)";
    std::wstring kb_s = u.bios_ready ? KeyboardLightingTypeName(u.caps->kb_type) : L"(Admin req.)";
    std::wstring hid_s = std::to_wstring(u.hid_dev_count) +
                         (u.hid_dev_count == 1 ? L" HID lighting device" : L" HID lighting devices");
    std::wstring unl_s = u.bios_ready ? (u.caps->design.extreme_mode_supported ? L"Supported (BIOS L8 0x04)" : L"Not supported")
                                      : L"(Admin req.)";
    std::wstring tp_s = u.bios_ready ? ThermalPolicyVersionName(u.caps->design.thermal_policy_version) : L"(Admin req.)";
    std::wstring gp_s = u.bios_ready ? (u.caps->gpu_power_supported ? L"cTGP + Dynamic Boost (PPAB)" : L"Not supported")
                                     : L"(Admin req.)";
    std::wstring psu_s = (u.bios_ready && u.caps->design.valid)
                             ? (std::to_wstring(u.caps->design.shipping_adapter_watts) + L" W (" +
                                (u.caps->is_desktop ? L"Desktop)" : L"Laptop)"))
                             : L"(Admin req.)";
    std::wstring xmp_s = !u.bios_ready
                             ? L"(Admin req.)"
                             : (u.caps->memory_xmp.valid
                                    ? (std::wstring(u.caps->memory_xmp.hp_certified ? L"HP Certified" : L"Supported") +
                                       (!u.caps->memory_xmp.speeds_mhz.empty()
                                            ? (L" (" + std::to_wstring(u.caps->memory_xmp.speeds_mhz.back()) + L" MHz)")
                                            : L""))
                                    : L"Standard / BIOS Managed");
    std::wstring brd_s = u.sys_info->baseboard_product;
    if (u.bios_ready && u.caps->load_line_supported) {
        brd_s += L" \u2022 LLC Lvl " + std::to_wstring(u.current_load_line) + L"/" +
                 std::to_wstring(u.caps->design.load_line_levels);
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
                         ? L"Starts silently in tray, restores keyboard lighting & enforces HP service block"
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
    c.DrawCard(c2, L"OFFICIAL OMEN HUB & HP SERVICES");

    bool hub_disabled = u.hub_status->IsEffectivelyDisabled();
    int active_svcs = static_cast<int>(u.hub_status->active_service_names.size());
    std::wstring hub_badge = hub_disabled
                                 ? L"Disabled (Boot-Enforced \u2022 Reversible)"
                                 : (L"Active (" + std::to_wstring(active_svcs) + L" svcs \u2022 " +
                                    std::to_wstring(u.hub_status->running_processes) + L" procs)");
    c.DrawTextStr(hub_badge, MakeRect(x0 + 240.0f, c2.top + 10.0f, x1 - 16.0f, c2.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(hub_disabled ? palette::kGreen : palette::kAmber),
                  TextAlign::Trailing);

    c.DrawTextStr(L"Disable Official OMEN Hub & HP Companion Services",
                  MakeRect(x0 + 16.0f, c2.top + 36.0f, x1 - 76.0f, c2.top + 56.0f),
                  FontRole::BodyBold, palette::Hex(palette::kTextPrimary));
    c.DrawTextStr(L"Stops OMEN Hub, HP Insights Analytics, HP HSA services (AppHelper/SysInfo/Network/Diags)",
                  MakeRect(x0 + 16.0f, c2.top + 56.0f, x1 - 76.0f, c2.top + 73.0f),
                  FontRole::Small, palette::Hex(palette::kTextMuted));
    c.DrawTextStr(L"& UWP background tasks. Enforced automatically on boot; toggle off anytime to restore.",
                  MakeRect(x0 + 16.0f, c2.top + 72.0f, x1 - 76.0f, c2.top + 89.0f),
                  FontRole::Small, palette::Hex(palette::kTextDim));
    c.DrawToggle(ID_TOGGLE_DISABLE_HUB,
                 MakeRect(x1 - 58.0f, c2.top + 48.0f, x1 - 16.0f, c2.top + 70.0f),
                 hub_disabled, st.hovered_id == ID_TOGGLE_DISABLE_HUB, IsProcessElevated());

    c.DrawLine(x0 + 16.0f, c2.top + 98.0f, x1 - 16.0f, c2.top + 98.0f, palette::Hex(palette::kBorder, 0.7f), 1.0f);

    float pill_w = (cw - 32.0f - 106.0f - 24.0f) / 3.0f;
    std::wstring svc_txt = (u.hub_status->total_hp_services == 0)
                               ? L"None installed"
                               : (active_svcs == 0
                                      ? (std::to_wstring(u.hub_status->disabled_hp_services) + L"/" +
                                         std::to_wstring(u.hub_status->total_hp_services) + L" disabled")
                                      : (std::to_wstring(active_svcs) + L" active / " +
                                         std::to_wstring(u.hub_status->disabled_hp_services) + L" off"));
    std::wstring task_txt = std::to_wstring(u.hub_status->enabled_tasks) + L" tasks" +
                            (u.hub_status->uwp_bg_active ? L" \u2022 UWP on" : L" \u2022 UWP off");
    const struct { const wchar_t* k; std::wstring v; uint32_t col; } hpills[3] = {
        {L"HP / OMEN PROCS", std::to_wstring(u.hub_status->running_processes) + L" running",
         u.hub_status->running_processes == 0 ? palette::kGreen : palette::kAmber},
        {L"HP SERVICES", svc_txt,
         active_svcs == 0 ? palette::kGreen : palette::kAmber},
        {L"TASKS & UWP BG", task_txt,
         (u.hub_status->enabled_tasks == 0 && !u.hub_status->uwp_bg_active) ? palette::kGreen : palette::kAmber},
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

void RenderPageOptimizer(AppState& st, float x0, float x1) {
    auto& c = st.canvas;
    const auto& u = st.ui;

    // Card 1: Instant Memory & Standby Booster
    UiRect c1 = MakeRect(x0, 62.0f, x1, 166.0f);
    c.DrawCard(c1, L"MEMORY BOOSTER");

    std::wstring ram_stat = FormatFloat1(static_cast<double>(u.tel.ram_used_mb) / 1024.0) + L" / " +
                            FormatFloat1(static_cast<double>(u.tel.ram_total_mb) / 1024.0) + L" GB Used (" +
                            std::to_wstring(u.tel.ram_load_pct) + L"%)";
    c.DrawTextStr(ram_stat, MakeRect(x0 + 200.0f, c1.top + 10.0f, x1 - 16.0f, c1.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(0xA855F7), TextAlign::Trailing);

    c.DrawTextStr(L"Flush Standby List & Trim Idle Processes",
                  MakeRect(x0 + 16.0f, c1.top + 34.0f, x1 - 160.0f, c1.top + 54.0f),
                  FontRole::BodyBold, palette::Hex(palette::kTextPrimary));
    c.DrawTextStr(L"Single-pass Win32 cleanup. Skips active windows, games, audio & security processes.",
                  MakeRect(x0 + 16.0f, c1.top + 54.0f, x1 - 160.0f, c1.top + 72.0f),
                  FontRole::Small, palette::Hex(palette::kTextMuted));

    std::wstring ram_res = IsProcessElevated()
                               ? L"Ready (Admin standby purge + process trim)"
                               : L"Ready (Elevate for full OS standby list purge)";
    uint32_t ram_col = palette::kTextDim;
    if (u.opt_has_ram) {
        ram_res = (u.opt_ram.freed_mb > 0)
                      ? (L"Last boost: +" + std::to_wstring(u.opt_ram.freed_mb) + L" MB available")
                      : L"Last boost: Memory already lean";
        ram_res += L"  \u2022  " + std::to_wstring(u.opt_ram.trimmed_procs) + L" apps trimmed";
        if (u.opt_ram.standby_purged) ram_res += L"  \u2022  Standby purged";
        ram_res += L"  (" + std::to_wstring(u.opt_ram.elapsed_ms) + L" ms)";
        ram_col = palette::kGreen;
    }
    c.DrawTextStr(ram_res, MakeRect(x0 + 16.0f, c1.top + 75.0f, x1 - 160.0f, c1.bottom - 10.0f),
                  FontRole::SmallBold, palette::Hex(ram_col));

    c.DrawButton(ID_OPT_BOOST_RAM, MakeRect(x1 - 146.0f, c1.top + 46.0f, x1 - 16.0f, c1.top + 82.0f),
                 u.opt_busy ? L"Working..." : L"Boost RAM", false,
                 st.hovered_id == ID_OPT_BOOST_RAM, !u.opt_busy, true);

    // Card 2: Streaming System Junk & Cache Cleaner
    UiRect c2 = MakeRect(x0, 176.0f, x1, 570.0f);
    c.DrawCard(c2, L"TEMP & CACHE CLEANER");

    std::wstring hdr_stat;
    uint32_t hdr_col = palette::kTextDim;
    if (u.opt_busy) {
        hdr_stat = L"Working...";
        hdr_col = palette::kAmber;
    } else if (u.opt_has_clean) {
        hdr_stat = L"Freed " + FormatBytesHuman(u.opt_clean->total_freed_bytes) +
                   L" (" + std::to_wstring(u.opt_clean->total_deleted_files) + L" files in " +
                   std::to_wstring(u.opt_clean->elapsed_ms) + L" ms)";
        hdr_col = palette::kGreen;
    } else if (u.opt_has_scan) {
        hdr_stat = L"Found " + FormatBytesHuman(u.opt_scan->total_bytes) +
                   L" (" + std::to_wstring(u.opt_scan->total_files) + L" files in " +
                   std::to_wstring(u.opt_scan->elapsed_ms) + L" ms)";
        hdr_col = palette::kCyan;
    } else {
        hdr_stat = L"Click Scan to inspect";
    }
    c.DrawTextStr(hdr_stat, MakeRect(x0 + 200.0f, c2.top + 10.0f, x1 - 16.0f, c2.top + 28.0f),
                  FontRole::SmallBold, palette::Hex(hdr_col), TextAlign::Trailing);

    uint64_t sel_bytes = 0;
    int sel_cats = 0;
    for (size_t i = 0; i < kCleanCategoryCount; ++i) {
        auto cat = static_cast<CleanCategory>(i);
        const auto& meta = GetCleanCategoryMeta(cat);
        bool checked = (st.cfg.optimizer_clean_mask & (1u << i)) != 0;
        if (checked) {
            ++sel_cats;
            if (u.opt_has_scan) sel_bytes += u.opt_scan->categories[i].bytes;
        }

        float ry = c2.top + 36.0f + static_cast<float>(i) * 44.0f;
        UiRect rr = MakeRect(x0 + 16.0f, ry, x1 - 16.0f, ry + 38.0f);
        c.FillRoundRect(rr, 8.0f, palette::Hex(palette::kBgControl));

        int tid = ID_OPT_CAT_BASE + static_cast<int>(i);
        c.DrawToggle(tid, MakeRect(rr.left + 10.0f, ry + 8.0f, rr.left + 52.0f, ry + 30.0f),
                     checked, st.hovered_id == tid, !u.opt_busy);

        c.DrawTextStr(meta.name, MakeRect(rr.left + 64.0f, ry + 3.0f, rr.right - 165.0f, ry + 20.0f),
                      FontRole::SmallBold,
                      palette::Hex(checked ? palette::kTextPrimary : palette::kTextMuted));
        c.DrawTextStr(meta.desc, MakeRect(rr.left + 64.0f, ry + 20.0f, rr.right - 165.0f, ry + 35.0f),
                      FontRole::Small, palette::Hex(palette::kTextDim));

        std::wstring sz_txt = L"-";
        uint32_t sz_col = palette::kTextDim;
        if (u.opt_has_clean && u.opt_clean->categories[i].scanned &&
            u.opt_clean->categories[i].freed_bytes > 0) {
            sz_txt = L"Freed " + FormatBytesHuman(u.opt_clean->categories[i].freed_bytes);
            sz_col = palette::kGreen;
        } else if (u.opt_has_scan && u.opt_scan->categories[i].scanned) {
            uint64_t b = u.opt_scan->categories[i].bytes;
            sz_txt = FormatBytesHuman(b);
            if (u.opt_scan->categories[i].files > 0) {
                sz_txt += L" (" + std::to_wstring(u.opt_scan->categories[i].files) + L")";
            }
            sz_col = (b >= 50ULL * 1024ULL * 1024ULL)
                         ? palette::kAmber
                         : (b > 0 ? palette::kCyan : palette::kTextDim);
        }
        c.DrawTextStr(sz_txt, MakeRect(rr.right - 164.0f, ry, rr.right - 12.0f, ry + 38.0f),
                      FontRole::Mono, palette::Hex(sz_col), TextAlign::Trailing);
    }

    c.DrawLine(x0 + 16.0f, c2.bottom - 50.0f, x1 - 16.0f, c2.bottom - 50.0f, palette::Hex(palette::kBorder, 0.7f), 1.0f);
    std::wstring foot = std::to_wstring(sel_cats) + L" targets selected";
    if (u.opt_has_scan) foot += L"  \u2022  " + FormatBytesHuman(sel_bytes) + L" reclaimable";
    c.DrawTextStr(foot, MakeRect(x0 + 16.0f, c2.bottom - 42.0f, x1 - 260.0f, c2.bottom - 10.0f),
                  FontRole::SmallBold, palette::Hex(palette::kTextMuted));

    c.DrawButton(ID_OPT_SCAN, MakeRect(x1 - 250.0f, c2.bottom - 41.0f, x1 - 156.0f, c2.bottom - 11.0f),
                 L"Scan", false, st.hovered_id == ID_OPT_SCAN, !u.opt_busy);
    c.DrawButton(ID_OPT_CLEAN, MakeRect(x1 - 148.0f, c2.bottom - 41.0f, x1 - 16.0f, c2.bottom - 11.0f),
                 u.opt_busy ? L"Working..." : L"Clean Selected", false,
                 st.hovered_id == ID_OPT_CLEAN, !u.opt_busy && sel_cats > 0, true);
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
    UINT d = (st.dpi > 0) ? st.dpi : 96u;
    float W = static_cast<float>(rc.right - rc.left) * 96.0f / static_cast<float>(d);
    float H = static_cast<float>(rc.bottom - rc.top) * 96.0f / static_cast<float>(d);
    if (W < 200.0f || H < 200.0f) return;

    if (!st.canvas.BeginFrame(st.hwnd, paint_dc, static_cast<float>(d), st.main_acrylic)) return;

    ULONGLONG now_ms = GetTickCount64();
    if (now_ms - st.last_ws_read_ms >= 1000ULL || st.ui.working_set_mb <= 0.0) {
        st.ui.working_set_mb = ReadWorkingSetMb();
        st.last_ws_read_ms = now_ms;
    }

    if (st.main_acrylic) {
        st.canvas.Clear({0.04f, 0.05f, 0.08f, 0.56f});
    } else {
        st.canvas.Clear(palette::Hex(palette::kBgApp));
    }
    RenderSidebar(st, H);

    float x0 = 224.0f;
    float x1 = W - 20.0f;

    const wchar_t* titles[9] = {
        L"Dashboard", L"Performance", L"Keyboard Lighting",
        L"Automation & HUD", L"Device Specs", L"Displays",
        L"System Optimizer", L"Settings", L"About"
    };
    st.canvas.DrawTextStr(titles[std::clamp(st.active_page, 0, 8)],
                          MakeRect(x0, 14.0f, x0 + 230.0f, 52.0f),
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

    std::wstring hw_hdr = st.ui.sys_info->model;
    if (st.active_page == 1 || st.active_page == 5) {
        const std::wstring prefix = L"OMEN Gaming Laptop ";
        if (hw_hdr.rfind(prefix, 0) == 0) hw_hdr = L"OMEN " + hw_hdr.substr(prefix.size());
    }
    if (!st.ui.sys_info->baseboard_product.empty()) hw_hdr += L"  \u2022  Board " + st.ui.sys_info->baseboard_product;
    if (!st.ui.sys_info->bios_version.empty()) hw_hdr += L"  \u2022  BIOS " + st.ui.sys_info->bios_version;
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
    else if (st.active_page == 6) RenderPageOptimizer(st, x0, x1);
    else if (st.active_page == 7) RenderPageSettings(st, x0, x1);
    else RenderPageAbout(st, x0, x1);

    st.canvas.DrawTextStr(st.ui.status_msg, MakeRect(x0, H - 26.0f, x1 - 110.0f, H - 6.0f),
                          FontRole::Small, palette::Hex(palette::kTextMuted));
    std::wstring mem = L"RAM " + FormatFloat1(st.ui.working_set_mb) + L" MB";
    st.canvas.DrawTextStr(mem, MakeRect(x1 - 110.0f, H - 26.0f, x1, H - 6.0f),
                          FontRole::Mono, palette::Hex(palette::kTextDim), TextAlign::Trailing);

    st.canvas.EndFrame();
}


}  // namespace badomen::gui
