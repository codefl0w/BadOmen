// I'm not to be feared
// Not to be resentful to
// And I will let you be
// Never forgetting you

#include "d2d_ui.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <dwmapi.h>
#include <objidl.h>
namespace Gdiplus {
using std::max;
using std::min;
}  // namespace Gdiplus
#include <gdiplus.h>

namespace badomen {

namespace {

constexpr float kPi = 3.14159265358979323846f;

ULONG_PTR g_gdiplus_token = 0;
int g_gdiplus_refs = 0;
Gdiplus::Font* g_shared_fonts[9]{};
Gdiplus::StringFormat* g_shared_formats[3][3]{};

void DestroySharedGdiplusObjects() {
    for (int a = 0; a < 3; ++a) {
        for (int v = 0; v < 3; ++v) {
            delete g_shared_formats[a][v];
            g_shared_formats[a][v] = nullptr;
        }
    }
    for (auto*& f : g_shared_fonts) {
        delete f;
        f = nullptr;
    }
}

void CreateSharedGdiplusObjects() {
    auto make_font = [](FontRole role, const wchar_t* family, float px_size, int style) {
        Gdiplus::FontFamily ff(family);
        if (ff.GetLastStatus() != Gdiplus::Ok) {
            Gdiplus::FontFamily fallback(role == FontRole::Mono ? L"Consolas" : L"Segoe UI");
            g_shared_fonts[static_cast<size_t>(role)] =
                new Gdiplus::Font(&fallback, px_size, style, Gdiplus::UnitPixel);
        } else {
            g_shared_fonts[static_cast<size_t>(role)] =
                new Gdiplus::Font(&ff, px_size, style, Gdiplus::UnitPixel);
        }
    };

    const wchar_t* ui_font = L"Segoe UI";
    make_font(FontRole::Brand,      ui_font, 19.0f, Gdiplus::FontStyleBold);
    make_font(FontRole::PageTitle,  ui_font, 20.5f, Gdiplus::FontStyleBold);
    make_font(FontRole::Section,    ui_font, 11.0f, Gdiplus::FontStyleBold);
    make_font(FontRole::Body,       ui_font, 13.0f, Gdiplus::FontStyleRegular);
    make_font(FontRole::BodyBold,   ui_font, 13.0f, Gdiplus::FontStyleBold);
    make_font(FontRole::Small,      ui_font, 11.5f, Gdiplus::FontStyleRegular);
    make_font(FontRole::SmallBold,  ui_font, 11.5f, Gdiplus::FontStyleBold);
    make_font(FontRole::GaugeValue, ui_font, 20.0f, Gdiplus::FontStyleBold);
    make_font(FontRole::Mono,       L"Cascadia Mono", 11.5f, Gdiplus::FontStyleRegular);

    const Gdiplus::StringAlignment h_aligns[3] = {
        Gdiplus::StringAlignmentNear,
        Gdiplus::StringAlignmentCenter,
        Gdiplus::StringAlignmentFar,
    };
    const Gdiplus::StringAlignment v_aligns[3] = {
        Gdiplus::StringAlignmentNear,
        Gdiplus::StringAlignmentCenter,
        Gdiplus::StringAlignmentFar,
    };
    for (int a = 0; a < 3; ++a) {
        for (int v = 0; v < 3; ++v) {
            auto* fmt = new Gdiplus::StringFormat(Gdiplus::StringFormat::GenericTypographic());
            fmt->SetFormatFlags(fmt->GetFormatFlags() |
                                Gdiplus::StringFormatFlagsNoWrap |
                                Gdiplus::StringFormatFlagsMeasureTrailingSpaces);
            fmt->SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
            fmt->SetAlignment(h_aligns[a]);
            fmt->SetLineAlignment(v_aligns[v]);
            g_shared_formats[a][v] = fmt;
        }
    }
}

bool AcquireGdiplus() {
    if (g_gdiplus_refs == 0) {
        Gdiplus::GdiplusStartupInput si{};
        if (Gdiplus::GdiplusStartup(&g_gdiplus_token, &si, nullptr) != Gdiplus::Ok) {
            return false;
        }
        CreateSharedGdiplusObjects();
    }
    ++g_gdiplus_refs;
    return true;
}

void ReleaseGdiplus() {
    if (g_gdiplus_refs > 0 && --g_gdiplus_refs == 0) {
        DestroySharedGdiplusObjects();
        Gdiplus::GdiplusShutdown(g_gdiplus_token);
        g_gdiplus_token = 0;
    }
}

bool PointInRect(const UiRect& r, float x, float y) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

Gdiplus::Color ToGpColor(UiColor c) {
    auto clamp_u8 = [](float v) -> BYTE {
        return static_cast<BYTE>(std::clamp(static_cast<int>(std::lround(v * 255.0f)), 0, 255));
    };
    return Gdiplus::Color(clamp_u8(c.a), clamp_u8(c.r), clamp_u8(c.g), clamp_u8(c.b));
}

UiColor ContrastingText(const RgbColor& c) {
    int luma = (c.r * 299 + c.g * 587 + c.b * 114) / 1000;
    return luma > 145 ? palette::Hex(0x0E1015) : palette::Hex(0xF8FAFC);
}

void AddRoundRectPath(Gdiplus::GraphicsPath& path, const UiRect& r, float radius) {
    float w = std::max(0.0f, r.right - r.left);
    float h = std::max(0.0f, r.bottom - r.top);
    float d = std::min(radius * 2.0f, std::min(w, h));
    if (d <= 0.5f) {
        path.AddRectangle(Gdiplus::RectF(r.left, r.top, w, h));
        return;
    }
    path.AddArc(r.left, r.top, d, d, 180.0f, 90.0f);
    path.AddArc(r.right - d, r.top, d, d, 270.0f, 90.0f);
    path.AddArc(r.right - d, r.bottom - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.left, r.bottom - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

}  // namespace

struct D2dCanvas::Impl {
    bool gdiplus_owned = false;
    HDC mem_dc = nullptr;
    HBITMAP dib = nullptr;
    HBITMAP old_bmp = nullptr;
    void* bits = nullptr;
    int buf_w = 0;
    int buf_h = 0;

    HDC paint_dc = nullptr;
    Gdiplus::Bitmap* gp_bmp = nullptr;
    Gdiplus::Graphics* gfx = nullptr;

    // Reusable GDI+ primitives to eliminate hundreds of per-frame heap alloc/frees.
    Gdiplus::SolidBrush* solid_br = nullptr;
    Gdiplus::Pen* stroke_pen = nullptr;
    Gdiplus::GraphicsPath* scratch_path = nullptr;

    ~Impl() {
        DiscardSurface();
        delete scratch_path;
        scratch_path = nullptr;
        delete stroke_pen;
        stroke_pen = nullptr;
        delete solid_br;
        solid_br = nullptr;
        if (gdiplus_owned) {
            ReleaseGdiplus();
            gdiplus_owned = false;
        }
    }

    void InitPrimitives() {
        if (!solid_br) solid_br = new Gdiplus::SolidBrush(Gdiplus::Color(255, 0, 0, 0));
        if (!stroke_pen) stroke_pen = new Gdiplus::Pen(Gdiplus::Color(255, 0, 0, 0), 1.0f);
        if (!scratch_path) scratch_path = new Gdiplus::GraphicsPath();
    }

    void DiscardSurface() {
        delete gfx;
        gfx = nullptr;
        delete gp_bmp;
        gp_bmp = nullptr;
        if (mem_dc) {
            if (old_bmp) SelectObject(mem_dc, old_bmp);
            DeleteDC(mem_dc);
            mem_dc = nullptr;
            old_bmp = nullptr;
        }
        if (dib) {
            DeleteObject(dib);
            dib = nullptr;
        }
        bits = nullptr;
        buf_w = 0;
        buf_h = 0;
    }

    bool EnsureSurface(int w, int h) {
        if (w <= 0 || h <= 0) return false;
        if (dib && mem_dc && gp_bmp && gfx && buf_w == w && buf_h == h) return true;

        DiscardSurface();

        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;  // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;

        HDC screen_dc = GetDC(nullptr);
        mem_dc = CreateCompatibleDC(screen_dc);
        dib = CreateDIBSection(screen_dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, screen_dc);

        if (!mem_dc || !dib || !bits) {
            DiscardSurface();
            return false;
        }
        old_bmp = static_cast<HBITMAP>(SelectObject(mem_dc, dib));
        buf_w = w;
        buf_h = h;

        // Wrap raw 32-bit DIB pixels in a premultiplied ARGB GDI+ Bitmap so DWM Acrylic
        // receives exact per-pixel alpha via a single BitBlt (zero D3D11/DXGI/WARP!).
        gp_bmp = new Gdiplus::Bitmap(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits));
        gfx = Gdiplus::Graphics::FromImage(gp_bmp);
        if (!gfx || gfx->GetLastStatus() != Gdiplus::Ok) {
            DiscardSurface();
            return false;
        }
        gfx->SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        gfx->SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        gfx->SetCompositingQuality(Gdiplus::CompositingQualityHighSpeed);
        return true;
    }
};

D2dCanvas::~D2dCanvas() {
    ReleaseResources();
}

bool D2dCanvas::Initialize() {
    if (impl_) return true;
    if (!AcquireGdiplus()) return false;

    impl_ = new Impl();
    impl_->gdiplus_owned = true;
    impl_->InitPrimitives();
    return true;
}

void D2dCanvas::Resize(UINT width_px, UINT height_px) {
    if (impl_ && width_px > 0 && height_px > 0) {
        if (impl_->buf_w != static_cast<int>(width_px) || impl_->buf_h != static_cast<int>(height_px)) {
            impl_->DiscardSurface();
        }
    }
}

void D2dCanvas::DiscardTarget() {
    if (impl_) impl_->DiscardSurface();
}

void D2dCanvas::ReleaseResources() {
    delete impl_;
    impl_ = nullptr;
    hits_.clear();
    hits_.shrink_to_fit();
}

bool D2dCanvas::BeginFrame(HWND hwnd, HDC paint_dc, float dpi, bool alpha_backdrop) {
    if (!paint_dc) return false;
    if (!impl_ && !Initialize()) return false;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (!impl_->EnsureSurface(w, h)) return false;

    hits_.clear();
    impl_->paint_dc = paint_dc;
    impl_->gfx->ResetTransform();
    float safe_dpi = (dpi > 0.0f) ? dpi : 96.0f;
    float scale = safe_dpi / 96.0f;
    impl_->gfx->ScaleTransform(scale, scale);
    impl_->gfx->SetTextRenderingHint(
        alpha_backdrop ? Gdiplus::TextRenderingHintAntiAliasGridFit
                       : Gdiplus::TextRenderingHintClearTypeGridFit);
    return true;
}

void D2dCanvas::EndFrame() {
    if (!impl_ || !impl_->paint_dc || !impl_->mem_dc) return;
    BitBlt(impl_->paint_dc, 0, 0, impl_->buf_w, impl_->buf_h, impl_->mem_dc, 0, 0, SRCCOPY);
    impl_->paint_dc = nullptr;
}

bool D2dCanvas::BeginFrameOffscreen(int width_px, int height_px, float dpi) {
    if (width_px <= 0 || height_px <= 0) return false;
    if (!impl_ && !Initialize()) return false;
    if (!impl_->EnsureSurface(width_px, height_px)) return false;

    hits_.clear();
    impl_->paint_dc = nullptr;
    impl_->gfx->ResetTransform();
    float safe_dpi = (dpi > 0.0f) ? dpi : 96.0f;
    float scale = safe_dpi / 96.0f;
    impl_->gfx->ScaleTransform(scale, scale);
    impl_->gfx->SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    return true;
}

bool D2dCanvas::EndFrameLayered(HWND hwnd, int x_px, int y_px, BYTE master_alpha) {
    if (!impl_ || !impl_->mem_dc || !hwnd) return false;
    HDC screen_dc = GetDC(nullptr);
    POINT pt_dst{x_px, y_px};
    POINT pt_src{0, 0};
    SIZE sz{impl_->buf_w, impl_->buf_h};
    BLENDFUNCTION bf{};
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = master_alpha;
    bf.AlphaFormat = AC_SRC_ALPHA;
    BOOL ok = UpdateLayeredWindow(hwnd, screen_dc, &pt_dst, &sz, impl_->mem_dc, &pt_src, 0, &bf, ULW_ALPHA);
    ReleaseDC(nullptr, screen_dc);
    return ok != FALSE;
}

void D2dCanvas::AddHit(int id, const UiRect& r, bool enabled, bool is_slider) {
    hits_.push_back({id, r, is_slider, enabled});
}

int D2dCanvas::HitTest(float x, float y, bool* out_is_slider) const {
    for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
        if (PointInRect(it->rect, x, y)) {
            if (out_is_slider) *out_is_slider = it->is_slider;
            return it->enabled ? it->id : 0;
        }
    }
    if (out_is_slider) *out_is_slider = false;
    return 0;
}

const HitTarget* D2dCanvas::FindHit(int id) const {
    for (const auto& h : hits_) {
        if (h.id == id) return &h;
    }
    return nullptr;
}

void D2dCanvas::Clear(UiColor col) {
    if (!impl_ || !impl_->gfx) return;
    impl_->gfx->Clear(ToGpColor(col));
}

void D2dCanvas::FillRect(const UiRect& r, UiColor col) {
    if (!impl_ || !impl_->gfx || !impl_->solid_br) return;
    impl_->solid_br->SetColor(ToGpColor(col));
    impl_->gfx->FillRectangle(impl_->solid_br, r.left, r.top, r.right - r.left, r.bottom - r.top);
}

void D2dCanvas::FillRoundRect(const UiRect& r, float radius, UiColor col) {
    if (!impl_ || !impl_->gfx || !impl_->solid_br || !impl_->scratch_path) return;
    impl_->scratch_path->Reset();
    AddRoundRectPath(*impl_->scratch_path, r, radius);
    impl_->solid_br->SetColor(ToGpColor(col));
    impl_->gfx->FillPath(impl_->solid_br, impl_->scratch_path);
}

void D2dCanvas::StrokeRoundRect(const UiRect& r, float radius, UiColor col, float width) {
    if (!impl_ || !impl_->gfx || !impl_->stroke_pen || !impl_->scratch_path) return;
    impl_->scratch_path->Reset();
    AddRoundRectPath(*impl_->scratch_path, r, radius);
    impl_->stroke_pen->SetColor(ToGpColor(col));
    impl_->stroke_pen->SetWidth(width);
    impl_->gfx->DrawPath(impl_->stroke_pen, impl_->scratch_path);
}

void D2dCanvas::DrawLine(float x1, float y1, float x2, float y2, UiColor col, float width) {
    if (!impl_ || !impl_->gfx || !impl_->stroke_pen) return;
    impl_->stroke_pen->SetColor(ToGpColor(col));
    impl_->stroke_pen->SetWidth(width);
    impl_->gfx->DrawLine(impl_->stroke_pen, x1, y1, x2, y2);
}

void D2dCanvas::FillCircle(float cx, float cy, float radius, UiColor col) {
    if (!impl_ || !impl_->gfx || !impl_->solid_br) return;
    impl_->solid_br->SetColor(ToGpColor(col));
    impl_->gfx->FillEllipse(impl_->solid_br, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);
}

void D2dCanvas::DrawTextStr(
    const std::wstring& text,
    const UiRect& r,
    FontRole role,
    UiColor col,
    TextAlign align,
    VAlign valign) {
    if (!impl_ || !impl_->gfx || !impl_->solid_br || text.empty()) return;
    Gdiplus::Font* font = g_shared_fonts[static_cast<size_t>(role)];
    Gdiplus::StringFormat* fmt = g_shared_formats[static_cast<size_t>(align)][static_cast<size_t>(valign)];
    if (!font || !fmt) return;

    impl_->solid_br->SetColor(ToGpColor(col));
    Gdiplus::RectF layout(r.left, r.top, std::max(0.0f, r.right - r.left), std::max(0.0f, r.bottom - r.top));
    impl_->gfx->DrawString(text.c_str(), static_cast<INT>(text.size()), font, layout, fmt, impl_->solid_br);
}

void D2dCanvas::DrawOmenDiamond(float cx, float cy, float half_size) {
    Gdiplus::PointF outer[4] = {
        {cx, cy - half_size},
        {cx + half_size, cy},
        {cx, cy + half_size},
        {cx - half_size, cy},
    };
    Gdiplus::LinearGradientBrush grad(
        Gdiplus::PointF(cx - half_size, cy - half_size),
        Gdiplus::PointF(cx + half_size, cy + half_size),
        ToGpColor(palette::Hex(0xFF4B5C)),
        ToGpColor(palette::Hex(0xB81D30)));
    impl_->gfx->FillPolygon(&grad, outer, 4);

    float inner = half_size * 0.42f;
    Gdiplus::PointF hole[4] = {
        {cx, cy - inner},
        {cx + inner, cy},
        {cx, cy + inner},
        {cx - inner, cy},
    };
    Gdiplus::SolidBrush dark(ToGpColor(palette::Hex(palette::kBgSidebar)));
    impl_->gfx->FillPolygon(&dark, hole, 4);
}

void D2dCanvas::DrawCard(const UiRect& r, const std::wstring& title) {
    FillRoundRect(r, 12.0f, palette::Hex(palette::kBgCard, 0.92f));
    StrokeRoundRect(r, 12.0f, palette::Hex(palette::kBorder), 1.0f);
    if (!title.empty()) {
        DrawTextStr(title, MakeRect(r.left + 16.0f, r.top + 12.0f, r.right - 16.0f, r.top + 28.0f),
                    FontRole::Section, palette::Hex(palette::kTextDim));
    }
}

void D2dCanvas::DrawNavItem(
    int id,
    const UiRect& r,
    const std::wstring& label,
    int icon_kind,
    bool active,
    bool hovered) {
    AddHit(id, r, true, false);
    if (active) {
        FillRoundRect(r, 9.0f, palette::Hex(palette::kAccentBg, 0.90f));
        FillRoundRect(MakeRect(r.left + 2.0f, r.top + 7.0f, r.left + 5.5f, r.bottom - 7.0f),
                      2.0f, palette::Hex(palette::kAccent));
    } else if (hovered) {
        FillRoundRect(r, 9.0f, palette::Hex(0x1E2230, 0.85f));
    }

    UiColor ic = active ? palette::Hex(palette::kAccentGlow)
                        : (hovered ? palette::Hex(palette::kTextPrimary) : palette::Hex(palette::kTextMuted));
    float cx = r.left + 24.0f;
    float cy = (r.top + r.bottom) * 0.5f;

    if (icon_kind == 0) {
        for (int row = 0; row < 2; ++row) {
            for (int col = 0; col < 2; ++col) {
                float x = cx - 6.0f + col * 7.0f;
                float y = cy - 6.0f + row * 7.0f;
                FillRoundRect(MakeRect(x, y, x + 5.0f, y + 5.0f), 1.2f, ic);
            }
        }
    } else if (icon_kind == 1) {
        Gdiplus::Pen pen(ToGpColor(ic), 1.6f);
        impl_->gfx->DrawEllipse(&pen, cx - 6.5f, cy - 6.5f, 13.0f, 13.0f);
        FillCircle(cx, cy, 2.0f, ic);
        DrawLine(cx, cy - 6.0f, cx, cy - 2.0f, ic, 1.5f);
        DrawLine(cx, cy + 2.0f, cx, cy + 6.0f, ic, 1.5f);
        DrawLine(cx - 6.0f, cy, cx - 2.0f, cy, ic, 1.5f);
        DrawLine(cx + 2.0f, cy, cx + 6.0f, cy, ic, 1.5f);
    } else if (icon_kind == 2) {
        StrokeRoundRect(MakeRect(cx - 8.0f, cy - 5.0f, cx + 8.0f, cy + 5.0f), 2.0f, ic, 1.5f);
        for (int k = 0; k < 4; ++k) {
            FillRect(MakeRect(cx - 5.5f + k * 3.2f, cy - 2.2f, cx - 3.5f + k * 3.2f, cy - 0.5f), ic);
        }
        FillRect(MakeRect(cx - 4.0f, cy + 1.2f, cx + 4.0f, cy + 2.8f), ic);
    } else if (icon_kind == 3) {
        StrokeRoundRect(MakeRect(cx - 7.0f, cy - 5.5f, cx + 7.0f, cy + 3.0f), 1.6f, ic, 1.5f);
        DrawLine(cx - 9.0f, cy + 5.5f, cx + 9.0f, cy + 5.5f, ic, 1.8f);
    } else if (icon_kind == 4) {
        StrokeRoundRect(MakeRect(cx - 5.5f, cy - 5.5f, cx + 5.5f, cy + 5.5f), 2.0f, ic, 1.5f);
        FillRoundRect(MakeRect(cx - 2.5f, cy - 2.5f, cx + 2.5f, cy + 2.5f), 0.8f, ic);
        DrawLine(cx - 8.0f, cy - 2.5f, cx - 5.5f, cy - 2.5f, ic, 1.3f);
        DrawLine(cx - 8.0f, cy + 2.5f, cx - 5.5f, cy + 2.5f, ic, 1.3f);
        DrawLine(cx + 5.5f, cy - 2.5f, cx + 8.0f, cy - 2.5f, ic, 1.3f);
        DrawLine(cx + 5.5f, cy + 2.5f, cx + 8.0f, cy + 2.5f, ic, 1.3f);
    } else if (icon_kind == 6) {
        // Lightning bolt icon for Automation & HUD
        Gdiplus::PointF bolt[6] = {
            {cx + 1.5f, cy - 7.5f},
            {cx - 5.2f, cy + 0.8f},
            {cx - 0.2f, cy + 0.8f},
            {cx - 1.8f, cy + 7.5f},
            {cx + 5.2f, cy - 1.0f},
            {cx + 0.2f, cy - 1.0f},
        };
        Gdiplus::SolidBrush br(ToGpColor(ic));
        impl_->gfx->FillPolygon(&br, bolt, 6);
    } else if (icon_kind == 7) {
        // Info circle (i) icon for About
        Gdiplus::Pen pen(ToGpColor(ic), 1.6f);
        impl_->gfx->DrawEllipse(&pen, cx - 6.8f, cy - 6.8f, 13.6f, 13.6f);
        FillCircle(cx, cy - 3.0f, 1.2f, ic);
        DrawLine(cx, cy - 0.5f, cx, cy + 4.2f, ic, 1.8f);
    } else if (icon_kind == 8) {
        // Sparkle / sweep icon for Optimizer
        Gdiplus::PointF star[8] = {
            {cx, cy - 7.5f},
            {cx + 2.0f, cy - 2.0f},
            {cx + 7.5f, cy},
            {cx + 2.0f, cy + 2.0f},
            {cx, cy + 7.5f},
            {cx - 2.0f, cy + 2.0f},
            {cx - 7.5f, cy},
            {cx - 2.0f, cy - 2.0f},
        };
        Gdiplus::SolidBrush br(ToGpColor(ic));
        impl_->gfx->FillPolygon(&br, star, 8);
    } else {
        Gdiplus::Pen pen(ToGpColor(ic), 1.7f);
        impl_->gfx->DrawEllipse(&pen, cx - 4.8f, cy - 4.8f, 9.6f, 9.6f);
        FillCircle(cx, cy, 1.6f, ic);
        for (int t = 0; t < 6; ++t) {
            float a = static_cast<float>(t) * (kPi / 3.0f);
            DrawLine(cx + 5.2f * std::cos(a), cy + 5.2f * std::sin(a),
                     cx + 7.4f * std::cos(a), cy + 7.4f * std::sin(a), ic, 1.8f);
        }
    }

    DrawTextStr(label, MakeRect(r.left + 42.0f, r.top, r.right - 10.0f, r.bottom),
                active ? FontRole::BodyBold : FontRole::Body,
                active ? palette::Hex(palette::kTextPrimary)
                       : (hovered ? palette::Hex(palette::kTextPrimary) : palette::Hex(palette::kTextMuted)));
}

void D2dCanvas::DrawButton(
    int id,
    const UiRect& r,
    const std::wstring& label,
    bool active,
    bool hovered,
    bool enabled,
    bool primary_cta,
    UiColor custom_accent) {
    AddHit(id, r, enabled, false);

    UiColor fill = palette::Hex(palette::kBgControl);
    UiColor border = palette::Hex(palette::kBorder);
    UiColor text_c = palette::Hex(palette::kTextPrimary);

    if (!enabled) {
        fill = palette::Hex(0x161822);
        border = palette::Hex(0x212533);
        text_c = palette::Hex(0x4B5563);
    } else if (primary_cta) {
        fill = hovered ? palette::Hex(palette::kAccentGlow) : custom_accent;
        border = fill;
        text_c = palette::Hex(0xFFFFFF);
    } else if (active) {
        fill = {custom_accent.r, custom_accent.g, custom_accent.b, 0.20f};
        border = custom_accent;
        text_c = palette::Hex(0xFFFFFF);
    } else if (hovered) {
        fill = palette::Hex(palette::kBgHover);
        border = palette::Hex(palette::kBorderLight);
    }

    FillRoundRect(r, 8.0f, fill);
    StrokeRoundRect(r, 8.0f, border, active ? 1.5f : 1.0f);
    DrawTextStr(label, r, active || primary_cta ? FontRole::SmallBold : FontRole::Small,
                text_c, TextAlign::Center);
}

void D2dCanvas::DrawModeCard(
    int id,
    const UiRect& r,
    const std::wstring& title,
    const std::wstring& subtitle,
    bool active,
    bool hovered,
    bool enabled,
    UiColor accent) {
    AddHit(id, r, enabled, false);

    UiColor active_fill = {accent.r, accent.g, accent.b, 0.18f};
    UiColor fill = !enabled ? palette::Hex(0x151720, 0.90f)
                            : (active ? active_fill
                                      : (hovered ? palette::Hex(palette::kBgCardAlt, 0.90f)
                                                 : palette::Hex(palette::kBgControl, 0.86f)));
    UiColor border = !enabled ? palette::Hex(0x202432)
                              : (active ? accent
                                        : (hovered ? palette::Hex(palette::kBorderLight) : palette::Hex(palette::kBorder)));

    FillRoundRect(r, 10.0f, fill);
    StrokeRoundRect(r, 10.0f, border, active ? 1.7f : 1.0f);

    if (enabled) {
        FillCircle(r.right - 14.0f, r.top + 14.0f, 3.5f,
                   active ? accent : palette::Hex(0x3B4256));
    }

    DrawTextStr(title, MakeRect(r.left + 14.0f, r.top + 10.0f, r.right - 26.0f, r.top + 30.0f),
                FontRole::BodyBold,
                enabled ? palette::Hex(palette::kTextPrimary) : palette::Hex(0x4B5563));
    DrawTextStr(subtitle, MakeRect(r.left + 14.0f, r.top + 30.0f, r.right - 12.0f, r.bottom - 8.0f),
                FontRole::Small,
                enabled ? (active ? palette::Hex(0xCBD5E1) : palette::Hex(palette::kTextMuted))
                        : palette::Hex(0x3F4756));
}

void D2dCanvas::DrawToggle(
    int id,
    const UiRect& r,
    bool on,
    bool hovered,
    bool enabled) {
    AddHit(id, r, enabled, false);
    float h = r.bottom - r.top;
    float rad = h * 0.5f;

    UiColor track = !enabled ? palette::Hex(0x1E2230)
                             : (on ? palette::Hex(palette::kGreen)
                                   : (hovered ? palette::Hex(0x3A4156) : palette::Hex(0x2B3042)));
    FillRoundRect(r, rad, track);

    float knob_r = rad - 3.0f;
    float knob_x = on ? (r.right - rad) : (r.left + rad);
    float knob_y = (r.top + r.bottom) * 0.5f;
    FillCircle(knob_x, knob_y, knob_r, enabled ? palette::Hex(0xFFFFFF) : palette::Hex(0x64748B));
}

void D2dCanvas::DrawSlider(
    int id,
    const UiRect& r,
    float value01,
    bool hovered,
    bool dragging,
    bool enabled,
    UiColor fill_col) {
    AddHit(id, r, enabled, true);
    float v = std::clamp(value01, 0.0f, 1.0f);
    float cy = (r.top + r.bottom) * 0.5f;
    float pad = 8.0f;
    float x0 = r.left + pad;
    float x1 = r.right - pad;
    float knob_x = x0 + (x1 - x0) * v;

    FillRoundRect(MakeRect(x0, cy - 3.0f, x1, cy + 3.0f), 3.0f, palette::Hex(0x282D3E));
    UiColor active_c = enabled ? fill_col : palette::Hex(0x475569);
    if (knob_x > x0 + 1.0f) {
        FillRoundRect(MakeRect(x0, cy - 3.0f, knob_x, cy + 3.0f), 3.0f, active_c);
    }
    if (enabled && (hovered || dragging)) {
        FillCircle(knob_x, cy, 11.0f, {active_c.r, active_c.g, active_c.b, 0.25f});
    }
    float tr = dragging ? 7.5f : 6.5f;
    FillCircle(knob_x, cy, tr, enabled ? palette::Hex(0xFFFFFF) : palette::Hex(0x64748B));
    Gdiplus::Pen ring(ToGpColor(active_c), 1.8f);
    impl_->gfx->DrawEllipse(&ring, knob_x - tr, cy - tr, tr * 2.0f, tr * 2.0f);
}

void D2dCanvas::DrawArcGauge(
    float cx,
    float cy,
    float radius,
    float progress01,
    UiColor arc_color,
    const std::wstring& value_text,
    const std::wstring& label_text,
    const std::wstring& sub_text) {
    float p = std::clamp(progress01, 0.0f, 1.0f);
    constexpr float start_deg = 135.0f;
    constexpr float sweep_total = 270.0f;

    auto draw_arc = [&](float sweep_deg, UiColor col) {
        if (sweep_deg <= 0.5f) return;
        Gdiplus::Pen pen(ToGpColor(col), 7.5f);
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        impl_->gfx->DrawArc(&pen, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f,
                            start_deg, sweep_deg);
    };

    draw_arc(sweep_total, palette::Hex(0x252A3A));
    if (p > 0.01f) {
        draw_arc(sweep_total * p, arc_color);
    }

    DrawTextStr(value_text,
                MakeRect(cx - radius, cy - 16.0f, cx + radius, cy + 12.0f),
                FontRole::GaugeValue, palette::Hex(palette::kTextPrimary), TextAlign::Center);
    DrawTextStr(label_text,
                MakeRect(cx - radius, cy + 12.0f, cx + radius, cy + 28.0f),
                FontRole::SmallBold, palette::Hex(palette::kTextMuted), TextAlign::Center);
    if (!sub_text.empty()) {
        DrawTextStr(sub_text,
                    MakeRect(cx - radius - 10.0f, cy + radius - 6.0f, cx + radius + 10.0f, cy + radius + 14.0f),
                    FontRole::Small, palette::Hex(palette::kTextDim), TextAlign::Center);
    }
}

UiRect D2dCanvas::DrawFanCurveEditor(
    const UiRect& r,
    const FanCurvePoints& pts,
    int live_temp_c,
    int live_target_pct,
    bool active,
    bool enabled,
    int point_id_base,
    int hovered_id,
    int dragging_id) {
    FillRoundRect(r, 10.0f, palette::Hex(0x11141C));
    StrokeRoundRect(r, 10.0f, palette::Hex(active ? palette::kAccent : palette::kBorder, active ? 0.65f : 1.0f),
                    active ? 1.3f : 1.0f);

    UiRect plot = MakeRect(r.left + 40.0f, r.top + 12.0f, r.right - 14.0f, r.bottom - 20.0f);
    float pw = std::max(10.0f, plot.right - plot.left);
    float ph = std::max(10.0f, plot.bottom - plot.top);

    auto map_x = [&](float temp_c) -> float {
        float t = (temp_c - static_cast<float>(kFanCurveMinTempC)) /
                  static_cast<float>(kFanCurveMaxTempC - kFanCurveMinTempC);
        return plot.left + std::clamp(t, 0.0f, 1.0f) * pw;
    };
    auto map_y = [&](float pct) -> float {
        float v = std::clamp(pct, 0.0f, 100.0f) / 100.0f;
        return plot.bottom - v * ph;
    };

    // Subtle emergency thermal zone highlight (>= 92 C -> forced 100%)
    float x_emerg = map_x(static_cast<float>(kFanCurveEmergencyTempC));
    FillRect(MakeRect(x_emerg, plot.top, plot.right, plot.bottom), palette::Hex(palette::kAccent, 0.12f));

    // Horizontal percentage grid lines (0%, 50%, 100%)
    const int y_ticks[3] = {0, 50, 100};
    for (int pct : y_ticks) {
        float gy = map_y(static_cast<float>(pct));
        DrawLine(plot.left, gy, plot.right, gy, palette::Hex(0x232838), 1.0f);
        DrawTextStr(std::to_wstring(pct) + L"%",
                    MakeRect(r.left + 2.0f, gy - 8.0f, plot.left - 5.0f, gy + 8.0f),
                    FontRole::Small, palette::Hex(palette::kTextDim), TextAlign::Trailing);
    }

    // Vertical temperature grid lines (40, 60, 80, 95 C)
    const int x_ticks[4] = {40, 60, 80, 95};
    for (int tc : x_ticks) {
        float gx = map_x(static_cast<float>(tc));
        DrawLine(gx, plot.top, gx, plot.bottom, palette::Hex(0x232838), 1.0f);
        DrawTextStr(std::to_wstring(tc) + L"\u00B0",
                    MakeRect(gx - 15.0f, plot.bottom + 2.0f, gx + 15.0f, r.bottom - 1.0f),
                    FontRole::Small, palette::Hex(palette::kTextDim), TextAlign::Center);
    }

    // Build curve polyline across full X domain [30 C .. 95 C]
    std::vector<Gdiplus::PointF> curve_pts;
    curve_pts.reserve(kFanCurvePointCount + 2);
    curve_pts.push_back({plot.left, map_y(static_cast<float>(pts[0].fan_pct))});
    for (size_t i = 0; i < kFanCurvePointCount; ++i) {
        curve_pts.push_back({map_x(static_cast<float>(pts[i].temp_c)), map_y(static_cast<float>(pts[i].fan_pct))});
    }
    curve_pts.push_back({plot.right, map_y(static_cast<float>(pts[kFanCurvePointCount - 1].fan_pct))});

    UiColor line_col = !enabled ? palette::Hex(0x4B5563)
                                : (active ? palette::Hex(palette::kAccentGlow) : palette::Hex(palette::kCyan));

    // Soft shaded fill beneath curve
    std::vector<Gdiplus::PointF> fill_poly = curve_pts;
    fill_poly.push_back({plot.right, plot.bottom});
    fill_poly.push_back({plot.left, plot.bottom});
    Gdiplus::LinearGradientBrush area_br(
        Gdiplus::PointF(plot.left, plot.top),
        Gdiplus::PointF(plot.left, plot.bottom),
        ToGpColor({line_col.r, line_col.g, line_col.b, active ? 0.28f : 0.16f}),
        ToGpColor({line_col.r, line_col.g, line_col.b, 0.02f}));
    impl_->gfx->FillPolygon(&area_br, fill_poly.data(), static_cast<INT>(fill_poly.size()));

    // Curve stroke
    Gdiplus::Pen curve_pen(ToGpColor(line_col), 2.1f);
    curve_pen.SetLineJoin(Gdiplus::LineJoinRound);
    impl_->gfx->DrawLines(&curve_pen, curve_pts.data(), static_cast<INT>(curve_pts.size()));

    // Live temperature indicator line & glowing marker
    if (live_temp_c > 0 && live_temp_c < 120) {
        float lx = map_x(static_cast<float>(live_temp_c));
        int eff_pct = (live_target_pct >= 0) ? live_target_pct
                                             : static_cast<int>(EvaluateFanCurveRaw(pts, live_temp_c));
        float ly = map_y(static_cast<float>(eff_pct));

        Gdiplus::Pen dash_pen(ToGpColor(palette::Hex(palette::kAmber, 0.70f)), 1.2f);
        dash_pen.SetDashStyle(Gdiplus::DashStyleDash);
        impl_->gfx->DrawLine(&dash_pen, lx, plot.top, lx, plot.bottom);
        FillCircle(lx, ly, 5.5f, palette::Hex(palette::kAmber, 0.28f));
        FillCircle(lx, ly, 3.0f, palette::Hex(palette::kAmber));
    }

    // 5 draggable control nodes
    int focus_idx = -1;
    for (size_t i = 0; i < kFanCurvePointCount; ++i) {
        int pid = point_id_base + static_cast<int>(i);
        float px = map_x(static_cast<float>(pts[i].temp_c));
        float py = map_y(static_cast<float>(pts[i].fan_pct));
        bool is_drag = (dragging_id == pid);
        bool is_hov = (hovered_id == pid);
        if (is_drag || is_hov) focus_idx = static_cast<int>(i);

        AddHit(pid, MakeRect(px - 9.0f, py - 9.0f, px + 9.0f, py + 9.0f), enabled, true);

        if (enabled && (is_drag || is_hov)) {
            FillCircle(px, py, 9.5f, {line_col.r, line_col.g, line_col.b, 0.28f});
        }
        float nr = is_drag ? 5.6f : (is_hov ? 5.2f : 4.2f);
        FillCircle(px, py, nr, enabled ? palette::Hex(0xFFFFFF) : palette::Hex(0x64748B));
        Gdiplus::Pen ring(ToGpColor(line_col), 1.8f);
        impl_->gfx->DrawEllipse(&ring, px - nr, py - nr, nr * 2.0f, nr * 2.0f);
    }

    // Crisp floating tooltip on hovered or actively dragged control point
    if (focus_idx >= 0) {
        const auto& fp = pts[static_cast<size_t>(focus_idx)];
        float fx = map_x(static_cast<float>(fp.temp_c));
        float fy = map_y(static_cast<float>(fp.fan_pct));
        std::wstring tip = std::to_wstring(fp.temp_c) + L"\u00B0C \u2022 " +
                           std::to_wstring(fp.fan_pct) + L"%";
        float tw = 66.0f;
        float th = 18.0f;
        float tx = std::clamp(fx - tw * 0.5f, plot.left + 2.0f, plot.right - tw - 2.0f);
        float ty = (fy - 26.0f >= plot.top) ? (fy - 26.0f) : (fy + 10.0f);
        UiRect tr = MakeRect(tx, ty, tx + tw, ty + th);
        FillRoundRect(tr, 5.0f, palette::Hex(0x0C0E14, 0.94f));
        StrokeRoundRect(tr, 5.0f, line_col, 1.0f);
        DrawTextStr(tip, tr, FontRole::SmallBold, palette::Hex(palette::kTextPrimary), TextAlign::Center);
    }

    return plot;
}

void D2dCanvas::DrawKeyboardVisualizer(
    const UiRect& r,
    const FourZoneColors& colors,
    bool backlight_on,
    uint8_t zone_count,
    int zone_id_base,
    int hovered_id,
    bool clickable) {
    FillRoundRect(r, 12.0f, palette::Hex(0x101218));
    StrokeRoundRect(r, 12.0f, palette::Hex(palette::kBorder), 1.2f);

    float pad_x = 14.0f;
    float pad_y = 12.0f;
    float inner_w = (r.right - r.left) - pad_x * 2.0f;
    float inner_h = (r.bottom - r.top) - pad_y * 2.0f;
    float ox = r.left + pad_x;
    float oy = r.top + pad_y;

    auto zone_color = [&](int z) -> RgbColor {
        if (!backlight_on) return {26, 30, 42};
        if (zone_count <= 1) return colors.zones[0];
        return colors.zones[z];
    };

    const int phys_z[3] = {2, 1, 0};
    const float region_x[4] = {0.0f, 6.0f / 18.0f, 13.0f / 18.0f, 1.0f};
    if (backlight_on) {
        for (int i = 0; i < 3; ++i) {
            RgbColor c = zone_color(phys_z[i]);
            UiRect glow = MakeRect(
                ox + inner_w * region_x[i] + 1.0f,
                oy + 1.0f,
                ox + inner_w * region_x[i + 1] - 1.0f,
                oy + inner_h - 1.0f);
            FillRoundRect(glow, 8.0f, palette::FromRgb(c, 0.12f));
        }
    }

    constexpr int kRows = 5;
    constexpr int kCols = 18;
    float gap = 3.5f;
    float kw = (inner_w - gap * (kCols - 1)) / static_cast<float>(kCols);
    float kh = (inner_h - gap * (kRows - 1)) / static_cast<float>(kRows);

    auto key_zone_for = [&](int row, int col) -> int {
        if (zone_count <= 1) return 0;
        if ((row == 1 && col == 2) || (row == 2 && col >= 1 && col <= 3)) return 3;
        if (col <= 5) return 2;
        if (col <= 12) return 1;
        return 0;
    };

    const UiColor base_key_bg = palette::Hex(0x131620);
    for (int row = 0; row < kRows; ++row) {
        for (int col = 0; col < kCols; ++col) {
            int span = 1;
            if (row == 4 && col == 4) span = 6;
            else if (row == 4 && col > 4 && col <= 9) continue;

            int z = key_zone_for(row, col);
            RgbColor c = zone_color(z);
            float x0 = ox + col * (kw + gap);
            float y0 = oy + row * (kh + gap);
            float x1 = x0 + span * kw + (span - 1) * gap;
            float y1 = y0 + kh;

            bool is_wasd = (zone_count > 1 && z == 3);
            bool is_hov = (hovered_id == zone_id_base + z);

            UiRect kr = MakeRect(x0, y0, x1, y1);
            UiColor fill_col = base_key_bg;
            if (backlight_on) {
                float a = is_wasd ? 0.36f : 0.22f;
                float inv = 1.0f - a;
                fill_col = {
                    (c.r / 255.0f) * a + base_key_bg.r * inv,
                    (c.g / 255.0f) * a + base_key_bg.g * inv,
                    (c.b / 255.0f) * a + base_key_bg.b * inv,
                    1.0f,
                };
            }
            UiColor border_col = backlight_on ? palette::FromRgb(c, is_hov ? 1.0f : 0.85f)
                                              : palette::Hex(0x282E3F);
            if (impl_ && impl_->gfx && impl_->scratch_path && impl_->solid_br && impl_->stroke_pen) {
                impl_->scratch_path->Reset();
                AddRoundRectPath(*impl_->scratch_path, kr, 3.5f);
                impl_->solid_br->SetColor(ToGpColor(fill_col));
                impl_->gfx->FillPath(impl_->solid_br, impl_->scratch_path);
                impl_->stroke_pen->SetColor(ToGpColor(border_col));
                impl_->stroke_pen->SetWidth(is_hov ? 1.5f : 1.0f);
                impl_->gfx->DrawPath(impl_->stroke_pen, impl_->scratch_path);
            }

            if (is_wasd) {
                const wchar_t* ch = (row == 1) ? L"W" : (col == 1 ? L"A" : (col == 2 ? L"S" : L"D"));
                DrawTextStr(ch, kr, FontRole::SmallBold,
                            backlight_on ? ContrastingText(c) : palette::Hex(palette::kTextMuted),
                            TextAlign::Center);
            }
        }
    }

    if (zone_count <= 1) {
        AddHit(zone_id_base, r, clickable, false);
    } else {
        UiRect r_left   = MakeRect(ox, oy, ox + 6 * (kw + gap) - gap, oy + inner_h);
        UiRect r_w      = MakeRect(ox + 2 * (kw + gap), oy + 1 * (kh + gap),
                                   ox + 3 * (kw + gap) - gap, oy + 2 * (kh + gap) - gap);
        UiRect r_asd    = MakeRect(ox + 1 * (kw + gap), oy + 2 * (kh + gap),
                                   ox + 4 * (kw + gap) - gap, oy + 3 * (kh + gap) - gap);
        UiRect r_center = MakeRect(ox + 6 * (kw + gap), oy, ox + 13 * (kw + gap) - gap, oy + inner_h);
        UiRect r_right  = MakeRect(ox + 13 * (kw + gap), oy, ox + inner_w, oy + inner_h);
        AddHit(zone_id_base + 2, r_left, clickable, false);
        AddHit(zone_id_base + 1, r_center, clickable, false);
        AddHit(zone_id_base + 0, r_right, clickable, false);
        AddHit(zone_id_base + 3, r_w, clickable, false);
        AddHit(zone_id_base + 3, r_asd, clickable, false);
    }
}

HICON CreateBadOmenTrayIcon() {
    constexpr int kSz = 32;
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = kSz;
    bi.bV5Height = -kSz;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask   = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask  = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    uint32_t* px = nullptr;
    HDC hdc = GetDC(nullptr);
    HBITMAP color_bmp = CreateDIBSection(hdc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS,
                                         reinterpret_cast<void**>(&px), nullptr, 0);
    ReleaseDC(nullptr, hdc);
    if (!color_bmp || !px) {
        if (color_bmp) DeleteObject(color_bmp);
        return nullptr;
    }

    const float c = (kSz - 1) * 0.5f;
    const float outer = 14.2f;
    const float inner = 6.2f;
    for (int y = 0; y < kSz; ++y) {
        for (int x = 0; x < kSz; ++x) {
            float d = std::fabs(x - c) + std::fabs(y - c);
            uint32_t col = 0x00000000u;
            if (d <= outer + 0.8f) {
                float a_out = std::clamp(outer + 0.8f - d, 0.0f, 1.0f);
                if (d < inner) {
                    float a_in = std::clamp(inner - d, 0.0f, 1.0f);
                    uint8_t a = static_cast<uint8_t>(a_out * 245);
                    uint8_t r = static_cast<uint8_t>(230 * (1.0f - a_in) + 18 * a_in);
                    uint8_t g = static_cast<uint8_t>(57 * (1.0f - a_in) + 20 * a_in);
                    uint8_t b = static_cast<uint8_t>(70 * (1.0f - a_in) + 28 * a_in);
                    col = (static_cast<uint32_t>(a) << 24) | (r << 16) | (g << 8) | b;
                } else {
                    float t = static_cast<float>(y) / static_cast<float>(kSz);
                    uint8_t r = static_cast<uint8_t>(255 - 45 * t);
                    uint8_t g = static_cast<uint8_t>(68 - 32 * t);
                    uint8_t b = static_cast<uint8_t>(84 - 30 * t);
                    uint8_t a = static_cast<uint8_t>(a_out * 255);
                    col = (static_cast<uint32_t>(a) << 24) | (r << 16) | (g << 8) | b;
                }
            }
            px[y * kSz + x] = col;
        }
    }

    HBITMAP mask_bmp = CreateBitmap(kSz, kSz, 1, 1, nullptr);
    if (!mask_bmp) {
        DeleteObject(color_bmp);
        return nullptr;
    }
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = color_bmp;
    ii.hbmMask = mask_bmp;
    HICON icon = CreateIconIndirect(&ii);

    DeleteObject(color_bmp);
    DeleteObject(mask_bmp);
    return icon;
}

bool ApplyWindowTranslucency(HWND hwnd, bool enable, BYTE fallback_alpha) {
    if (!hwnd) return false;
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    auto refresh_frame = [&]() {
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    };

    if (!enable) {
        DWORD none = 1;  // DWMSBT_NONE
        DwmSetWindowAttribute(hwnd, 38 /*DWMWA_SYSTEMBACKDROP_TYPE*/, &none, sizeof(none));
        MARGINS m{0, 0, 0, 0};
        DwmExtendFrameIntoClientArea(hwnd, &m);
        if (ex & WS_EX_LAYERED) {
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex & ~WS_EX_LAYERED);
        }
        refresh_frame();
        return false;
    }

    if (ex & WS_EX_LAYERED) {
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex & ~WS_EX_LAYERED);
    }
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
    DWORD acrylic = 3;  // DWMSBT_TRANSIENTWINDOW (frosted Acrylic)
    HRESULT hr = DwmSetWindowAttribute(hwnd, 38 /*DWMWA_SYSTEMBACKDROP_TYPE*/, &acrylic, sizeof(acrylic));
    if (SUCCEEDED(hr)) {
        MARGINS m{-1, -1, -1, -1};
        if (SUCCEEDED(DwmExtendFrameIntoClientArea(hwnd, &m))) {
            refresh_frame();
            return true;
        }
    }

    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED);
    SetLayeredWindowAttributes(hwnd, 0, fallback_alpha, LWA_ALPHA);
    refresh_frame();
    return false;
}

}  // namespace badomen
