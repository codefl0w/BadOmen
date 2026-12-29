#include "fan_curve.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace badomen {

const wchar_t* FanCurvePresetName(FanCurvePreset preset) {
    switch (preset) {
        case FanCurvePreset::Quiet:      return L"Quiet";
        case FanCurvePreset::Balanced:   return L"Balanced";
        case FanCurvePreset::Aggressive: return L"Aggressive";
        default:                         return L"Custom";
    }
}

FanCurvePoints GetFanCurvePreset(FanCurvePreset preset) {
    switch (preset) {
        case FanCurvePreset::Quiet:
            return {{{45, 15}, {60, 30}, {72, 48}, {82, 72}, {90, 100}}};
        case FanCurvePreset::Aggressive:
            return {{{35, 30}, {50, 50}, {65, 72}, {75, 90}, {84, 100}}};
        case FanCurvePreset::Balanced:
        default:
            return {{{40, 20}, {55, 35}, {68, 55}, {78, 80}, {88, 100}}};
    }
}

FanCurvePreset DetectFanCurvePreset(const FanCurvePoints& pts) {
    if (pts == GetFanCurvePreset(FanCurvePreset::Quiet)) return FanCurvePreset::Quiet;
    if (pts == GetFanCurvePreset(FanCurvePreset::Balanced)) return FanCurvePreset::Balanced;
    if (pts == GetFanCurvePreset(FanCurvePreset::Aggressive)) return FanCurvePreset::Aggressive;
    return FanCurvePreset::Custom;
}

void SanitizeFanCurve(FanCurvePoints& pts) {
    for (auto& p : pts) {
        p.temp_c = std::clamp<uint8_t>(p.temp_c, kFanCurveMinTempC, kFanCurveMaxTempC);
        p.fan_pct = std::clamp<uint8_t>(p.fan_pct, 0, 100);
    }

    // Clamp max start temp so all 5 points can keep >= kFanCurveMinTempGapC spacing.
    const uint8_t max_first_temp =
        static_cast<uint8_t>(kFanCurveMaxTempC - (kFanCurvePointCount - 1) * kFanCurveMinTempGapC);
    if (pts[0].temp_c > max_first_temp) {
        pts[0].temp_c = max_first_temp;
    }

    for (size_t i = 1; i < kFanCurvePointCount; ++i) {
        uint8_t min_t = static_cast<uint8_t>(pts[i - 1].temp_c + kFanCurveMinTempGapC);
        uint8_t max_t = static_cast<uint8_t>(
            kFanCurveMaxTempC - (kFanCurvePointCount - 1 - i) * kFanCurveMinTempGapC);
        pts[i].temp_c = std::clamp<uint8_t>(pts[i].temp_c, min_t, max_t);
        if (pts[i].fan_pct < pts[i - 1].fan_pct) {
            pts[i].fan_pct = pts[i - 1].fan_pct;
        }
    }
}

void MoveFanCurvePoint(FanCurvePoints& pts, size_t idx, uint8_t new_temp_c, uint8_t new_fan_pct) {
    if (idx >= kFanCurvePointCount) return;

    uint8_t min_t = (idx == 0)
                        ? kFanCurveMinTempC
                        : static_cast<uint8_t>(pts[idx - 1].temp_c + kFanCurveMinTempGapC);
    uint8_t max_t = (idx + 1 == kFanCurvePointCount)
                        ? kFanCurveMaxTempC
                        : static_cast<uint8_t>(pts[idx + 1].temp_c - kFanCurveMinTempGapC);

    pts[idx].temp_c = std::clamp<uint8_t>(new_temp_c, min_t, max_t);
    pts[idx].fan_pct = std::clamp<uint8_t>(new_fan_pct, 0, 100);

    // Push neighbor percentages smoothly to preserve monotonic non-decreasing shape.
    for (size_t i = idx; i > 0; --i) {
        if (pts[i - 1].fan_pct > pts[i].fan_pct) {
            pts[i - 1].fan_pct = pts[i].fan_pct;
        }
    }
    for (size_t i = idx + 1; i < kFanCurvePointCount; ++i) {
        if (pts[i].fan_pct < pts[i - 1].fan_pct) {
            pts[i].fan_pct = pts[i - 1].fan_pct;
        }
    }
}

uint8_t EvaluateFanCurveRaw(const FanCurvePoints& pts, int temp_c) {
    if (temp_c >= static_cast<int>(kFanCurveEmergencyTempC)) {
        return 100;
    }

    uint8_t pct = pts[0].fan_pct;
    if (temp_c <= static_cast<int>(pts[0].temp_c)) {
        pct = pts[0].fan_pct;
    } else if (temp_c >= static_cast<int>(pts[kFanCurvePointCount - 1].temp_c)) {
        pct = pts[kFanCurvePointCount - 1].fan_pct;
    } else {
        for (size_t i = 0; i + 1 < kFanCurvePointCount; ++i) {
            int t0 = pts[i].temp_c;
            int t1 = pts[i + 1].temp_c;
            if (temp_c >= t0 && temp_c <= t1) {
                if (t1 <= t0) {
                    pct = pts[i + 1].fan_pct;
                } else {
                    double frac = static_cast<double>(temp_c - t0) / static_cast<double>(t1 - t0);
                    double val = static_cast<double>(pts[i].fan_pct) +
                                 frac * static_cast<double>(pts[i + 1].fan_pct - pts[i].fan_pct);
                    pct = static_cast<uint8_t>(std::clamp<int>(static_cast<int>(std::lround(val)), 0, 100));
                }
                break;
            }
        }
    }

    if (temp_c >= static_cast<int>(kFanCurveHighSafetyTempC) && pct < kFanCurveHighSafetyMinPct) {
        pct = kFanCurveHighSafetyMinPct;
    }
    return pct;
}

std::wstring FormatFanCurve(const FanCurvePoints& pts) {
    std::wstring out;
    for (size_t i = 0; i < kFanCurvePointCount; ++i) {
        if (i > 0) out += L",";
        out += std::to_wstring(pts[i].temp_c) + L":" + std::to_wstring(pts[i].fan_pct);
    }
    return out;
}

bool ParseFanCurve(const std::wstring& text, FanCurvePoints& out) {
    if (text.empty()) return false;

    FanCurvePoints parsed{};
    size_t idx = 0;
    size_t start = 0;

    while (start < text.size() && idx < kFanCurvePointCount) {
        size_t comma = text.find(L',', start);
        std::wstring token = (comma == std::wstring::npos) ? text.substr(start) : text.substr(start, comma - start);
        size_t colon = token.find(L':');
        if (colon == std::wstring::npos || colon == 0 || colon + 1 >= token.size()) {
            return false;
        }
        try {
            int t = std::stoi(token.substr(0, colon));
            int p = std::stoi(token.substr(colon + 1));
            parsed[idx].temp_c = static_cast<uint8_t>(std::clamp(t, 0, 120));
            parsed[idx].fan_pct = static_cast<uint8_t>(std::clamp(p, 0, 100));
        } catch (...) {
            return false;
        }
        ++idx;
        if (comma == std::wstring::npos) break;
        start = comma + 1;
    }

    if (idx != kFanCurvePointCount) return false;
    SanitizeFanCurve(parsed);
    out = parsed;
    return true;
}

FanCurveSensorReading ResolveFanCurveSensor(
    int cpu_temp_c,
    int gpu_temp_c,
    int bios_ir_temp_c,
    int bios_pch_temp_c,
    int bios_vrm_temp_c) {
    FanCurveSensorReading out{};
    out.has_cpu_temp = (cpu_temp_c >= 15 && cpu_temp_c <= 115);

    auto consider = [&](int t, const wchar_t* name) {
        if (t >= 15 && t <= 115 && t > out.temp_c) {
            out.temp_c = t;
            out.source_label = std::wstring(name) + L" " + std::to_wstring(t) + L"\u00B0C";
        }
    };
    consider(cpu_temp_c, L"CPU");
    consider(gpu_temp_c, L"GPU");
    consider(bios_ir_temp_c, L"Chassis IR");
    consider(bios_vrm_temp_c, L"VRM");
    consider(bios_pch_temp_c, L"PCH");

    if (out.source_label.empty()) {
        out.source_label = L"No sensor";
    }
    return out;
}

void FanCurveController::Reset() {
    initialized_ = false;
    last_pct_ = 0;
    last_trigger_temp_c_ = 0;
}

uint8_t FanCurveController::Update(const FanCurvePoints& pts, int temp_c) {
    const uint8_t raw = EvaluateFanCurveRaw(pts, temp_c);

    if (!initialized_) {
        initialized_ = true;
        last_pct_ = raw;
        last_trigger_temp_c_ = temp_c;
        return last_pct_;
    }

    // Immediate emergency response.
    if (temp_c >= static_cast<int>(kFanCurveEmergencyTempC)) {
        last_pct_ = 100;
        last_trigger_temp_c_ = temp_c;
        return last_pct_;
    }

    // Ramp UP promptly when temperature pushes target speed higher (>= 2% delta).
    if (raw > last_pct_) {
        if (raw - last_pct_ >= 2 || raw == 100) {
            last_pct_ = raw;
            last_trigger_temp_c_ = temp_c;
        }
        return last_pct_;
    }

    // Ramp DOWN with 2 C thermal hysteresis deadband and smooth max 8% step per tick.
    if (raw < last_pct_) {
        constexpr int kHysteresisC = 2;
        constexpr uint8_t kMaxStepDownPct = 8;
        if (temp_c <= last_trigger_temp_c_ - kHysteresisC || (last_pct_ - raw) >= 6) {
            uint8_t diff = static_cast<uint8_t>(last_pct_ - raw);
            uint8_t step = std::min<uint8_t>(diff, kMaxStepDownPct);
            last_pct_ = static_cast<uint8_t>(last_pct_ - step);
            if (last_pct_ == raw) {
                last_trigger_temp_c_ = temp_c;
            }
        }
    }

    return last_pct_;
}

}  // namespace badomen
