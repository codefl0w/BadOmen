#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "fan_curve.h"
#include "omen_hw.h"

#include <cstdint>
#include <string>
#include <vector>

namespace badomen {

struct UiColor {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 1.0f;
};

struct UiRect {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;
};

inline UiRect MakeRect(float l, float t, float r, float b) {
    return {l, t, r, b};
}

enum class TextAlign {
    Leading,
    Center,
    Trailing,
};

enum class VAlign {
    Top,
    Center,
    Bottom,
};

// Modern dark-mode color palette.
namespace palette {
inline UiColor Hex(uint32_t rgb, float a = 1.0f) {
    return {
        static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
        static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
        static_cast<float>(rgb & 0xFF) / 255.0f,
        a,
    };
}

inline UiColor FromRgb(const RgbColor& c, float a = 1.0f) {
    return {c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, a};
}

constexpr uint32_t kBgApp       = 0x0E0F14;
constexpr uint32_t kBgSidebar   = 0x13151C;
constexpr uint32_t kBgCard      = 0x191C26;
constexpr uint32_t kBgCardAlt   = 0x1F2330;
constexpr uint32_t kBgControl   = 0x242938;
constexpr uint32_t kBgHover     = 0x2D3346;
constexpr uint32_t kBorder      = 0x2A2F40;
constexpr uint32_t kBorderLight = 0x3D445C;
constexpr uint32_t kAccent      = 0xE63946;  // OMEN crimson
constexpr uint32_t kAccentGlow  = 0xFF4D5A;
constexpr uint32_t kAccentBg    = 0x33161C;
constexpr uint32_t kCyan        = 0x22D3EE;
constexpr uint32_t kGreen       = 0x22C55E;
constexpr uint32_t kAmber       = 0xF59E0B;
constexpr uint32_t kTextPrimary = 0xF1F5F9;
constexpr uint32_t kTextMuted   = 0x94A3B8;
constexpr uint32_t kTextDim     = 0x64748B;
}  // namespace palette

enum class FontRole {
    Brand,
    PageTitle,
    Section,
    Body,
    BodyBold,
    Small,
    SmallBold,
    GaugeValue,
    Mono,
};

// Interactive hit target registered during layout/paint (guarantees 1:1 hitbox accuracy).
struct HitTarget {
    int id = 0;
    UiRect rect{};
    bool is_slider = false;
    bool enabled = true;
};

// Ultra-lightweight anti-aliased GDI+ software renderer targeting a 32-bit premultiplied ARGB
// DIBSection. Supports Windows 11 frosted Acrylic backdrop without loading D3D11/DXGI/WARP
// or waking the discrete GPU, keeping memory and thread count minimal.
class D2dCanvas {
public:
    D2dCanvas() = default;
    ~D2dCanvas();

    D2dCanvas(const D2dCanvas&) = delete;
    D2dCanvas& operator=(const D2dCanvas&) = delete;

    bool Initialize();
    void Resize(UINT width_px, UINT height_px);
    void DiscardTarget();
    void ReleaseResources();

    bool BeginFrame(HWND hwnd, HDC paint_dc, float dpi, bool alpha_backdrop = false);
    void EndFrame();

    // Offscreen per-pixel alpha frame for UpdateLayeredWindow overlays (Floating Vitals HUD).
    bool BeginFrameOffscreen(int width_px, int height_px, float dpi);
    bool EndFrameLayered(HWND hwnd, int x_px, int y_px, BYTE master_alpha = 255);

    // Hit-test registry (cleared on every BeginFrame).
    void AddHit(int id, const UiRect& r, bool enabled = true, bool is_slider = false);
    int HitTest(float x, float y, bool* out_is_slider = nullptr) const;
    const HitTarget* FindHit(int id) const;

    // Primitive drawing helpers (all coordinates in DIPs at 96 DPI).
    void Clear(UiColor col);
    void FillRect(const UiRect& r, UiColor col);
    void FillRoundRect(const UiRect& r, float radius, UiColor col);
    void StrokeRoundRect(const UiRect& r, float radius, UiColor col, float width = 1.0f);
    void DrawLine(float x1, float y1, float x2, float y2, UiColor col, float width = 1.0f);
    void FillCircle(float cx, float cy, float radius, UiColor col);

    void DrawTextStr(
        const std::wstring& text,
        const UiRect& r,
        FontRole role,
        UiColor col,
        TextAlign align = TextAlign::Leading,
        VAlign valign = VAlign::Center);

    // High-level modern widgets
    void DrawOmenDiamond(float cx, float cy, float half_size);
    void DrawCard(const UiRect& r, const std::wstring& title = L"");

    void DrawNavItem(
        int id,
        const UiRect& r,
        const std::wstring& label,
        int icon_kind,  // 0=dashboard, 1=fan, 2=keyboard, 3=device, 4=gpu, 5=settings, 6=automation, 7=about
        bool active,
        bool hovered);

    void DrawButton(
        int id,
        const UiRect& r,
        const std::wstring& label,
        bool active,
        bool hovered,
        bool enabled = true,
        bool primary_cta = false,
        UiColor custom_accent = palette::Hex(palette::kAccent));

    void DrawModeCard(
        int id,
        const UiRect& r,
        const std::wstring& title,
        const std::wstring& subtitle,
        bool active,
        bool hovered,
        bool enabled = true,
        UiColor accent = palette::Hex(palette::kAccent));

    void DrawToggle(
        int id,
        const UiRect& r,
        bool on,
        bool hovered,
        bool enabled = true);

    void DrawSlider(
        int id,
        const UiRect& r,
        float value01,
        bool hovered,
        bool dragging,
        bool enabled = true,
        UiColor fill_col = palette::Hex(palette::kAccent));

    void DrawArcGauge(
        float cx,
        float cy,
        float radius,
        float progress01,
        UiColor arc_color,
        const std::wstring& value_text,
        const std::wstring& label_text,
        const std::wstring& sub_text = L"");

    // Interactive 5-point custom fan curve chart; returns inner plot bounds for pointer-to-value mapping.
    UiRect DrawFanCurveEditor(
        const UiRect& r,
        const FanCurvePoints& pts,
        int live_temp_c,
        int live_target_pct,
        bool active,
        bool enabled,
        int point_id_base,
        int hovered_id,
        int dragging_id);

    // Interactive glowing laptop keyboard visualizer with real keycap layout.
    void DrawKeyboardVisualizer(
        const UiRect& r,
        const FourZoneColors& colors,
        bool backlight_on,
        uint8_t zone_count,
        int zone_id_base,
        int hovered_id,
        bool clickable);

private:
    struct Impl;
    Impl* impl_ = nullptr;
    std::vector<HitTarget> hits_;
};

// Creates a crisp 32x32 OMEN-diamond HICON in memory for the window and system tray.
HICON CreateBadOmenTrayIcon();

// Applies Windows 11 Acrylic backdrop (if supported) or layered translucency fallback.
// Returns true if native DWM Acrylic backdrop is active (caller should paint semi-transparent background).
bool ApplyWindowTranslucency(HWND hwnd, bool enable, BYTE fallback_alpha = 232);

}  // namespace badomen
