#include "fan_curve.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cwchar>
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

FanCurvePoints GetProfileAutoFanCurve(ThermalProfile profile) {
    // Modeled on HP AdaptivePowerControlV1 SwFanControlCustom* tables:
    // - Balanced: whisper-quiet at idle, steady moderate cooling under load
    // - Performance: active floor, strong ramp across gaming temps
    // - Unleashed: rapid early ramp to full speed under heavy sustained load
    switch (profile) {
        case ThermalProfile::Unleashed:
            return {{{45, 28}, {60, 48}, {68, 68}, {74, 85}, {84, 100}}};
        case ThermalProfile::Performance:
            return {{{50, 22}, {64, 38}, {72, 56}, {80, 74}, {88, 92}}};
        case ThermalProfile::Balanced:
        default:
            return {{{54, 0}, {64, 24}, {74, 40}, {82, 58}, {90, 82}}};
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

    auto parse_int_strict = [](const std::wstring& s, int& val) -> bool {
        size_t b = 0;
        size_t e = s.size();
        while (b < e && (s[b] == L' ' || s[b] == L'\t' || s[b] == L'\r' || s[b] == L'\n')) ++b;
        while (e > b && (s[e - 1] == L' ' || s[e - 1] == L'\t' || s[e - 1] == L'\r' || s[e - 1] == L'\n')) --e;
        if (b == e) return false;
        std::wstring trimmed = s.substr(b, e - b);
        wchar_t* end = nullptr;
        errno = 0;
        long v = wcstol(trimmed.c_str(), &end, 10);
        if (errno != 0 || !end || *end != L'\0') return false;
        if (v < -1000 || v > 1000) return false;
        val = static_cast<int>(v);
        return true;
    };

    FanCurvePoints parsed{};
    size_t idx = 0;
    size_t start = 0;
    bool ended_with_comma = false;

    while (start < text.size()) {
        if (idx >= kFanCurvePointCount) return false;
        size_t comma = text.find(L',', start);
        std::wstring token = (comma == std::wstring::npos) ? text.substr(start) : text.substr(start, comma - start);
        size_t colon = token.find(L':');
        if (colon == std::wstring::npos || colon == 0 || colon + 1 >= token.size()) {
            return false;
        }
        int t = 0;
        int p = 0;
        if (!parse_int_strict(token.substr(0, colon), t) ||
            !parse_int_strict(token.substr(colon + 1), p)) {
            return false;
        }
        parsed[idx].temp_c = static_cast<uint8_t>(std::clamp(t, 0, 120));
        parsed[idx].fan_pct = static_cast<uint8_t>(std::clamp(p, 0, 100));
        ++idx;
        if (comma == std::wstring::npos) {
            ended_with_comma = false;
            break;
        }
        ended_with_comma = true;
        start = comma + 1;
    }

    if (idx != kFanCurvePointCount || ended_with_comma) return false;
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
    has_ewma_cpu_ = false;
    ewma_cpu_c_ = 0.0;
    invalid_cpu_ticks_ = 0;
    has_ewma_other_ = false;
    ewma_other_c_ = 0.0;
    smoothed_temp_c_ = 0;
}

uint8_t FanCurveController::UpdateSensors(
    const FanCurvePoints& pts,
    int raw_cpu_c,
    int raw_gpu_c,
    int raw_chassis_c) {
    const bool valid_cpu = (raw_cpu_c >= 15 && raw_cpu_c <= 115);
    const bool valid_gpu = (raw_gpu_c >= 15 && raw_gpu_c <= 115);
    const bool valid_ir = (raw_chassis_c >= 15 && raw_chassis_c <= 90);

    // Asymmetric EWMA on CPU temp matching HP SwFanControl.CalculateEWMA:
    // slow ramp-up (0.08) rejects brief 1-2s Ryzen/Intel boost spikes, fast decay (0.45)
    // lets fans spin back down promptly once load ends.
    if (valid_cpu) {
        invalid_cpu_ticks_ = 0;
        if (!has_ewma_cpu_) {
            ewma_cpu_c_ = static_cast<double>(raw_cpu_c);
            has_ewma_cpu_ = true;
        } else {
            double alpha = (static_cast<double>(raw_cpu_c) > ewma_cpu_c_) ? 0.08 : 0.45;
            ewma_cpu_c_ = alpha * static_cast<double>(raw_cpu_c) + (1.0 - alpha) * ewma_cpu_c_;
        }
    } else if (has_ewma_cpu_ && ++invalid_cpu_ticks_ >= 3) {
        has_ewma_cpu_ = false;
        ewma_cpu_c_ = 0.0;
    }

    // Fast EWMA on GPU temp (high thermal mass, minimal micro-spikes).
    // Clear stale GPU temp immediately when Hybrid/Optimus dGPU enters Runtime D3 sleep.
    if (valid_gpu) {
        if (!has_ewma_other_) {
            ewma_other_c_ = static_cast<double>(raw_gpu_c);
            has_ewma_other_ = true;
        } else {
            constexpr double kAlphaGpu = 0.60;
            ewma_other_c_ = kAlphaGpu * static_cast<double>(raw_gpu_c) + (1.0 - kAlphaGpu) * ewma_other_c_;
        }
    } else {
        has_ewma_other_ = false;
        ewma_other_c_ = 0.0;
    }

    // Fail-safe floor when zero valid thermal sensors are available (never allow 0% fans blind).
    if (!has_ewma_cpu_ && !has_ewma_other_ && !valid_ir) {
        smoothed_temp_c_ = 0;
        initialized_ = true;
        last_pct_ = std::max<uint8_t>(last_pct_, 50u);
        last_trigger_temp_c_ = 0;
        return last_pct_;
    }

    int eff_temp = -1;
    if (has_ewma_cpu_) eff_temp = std::max(eff_temp, static_cast<int>(std::lround(ewma_cpu_c_)));
    if (has_ewma_other_) eff_temp = std::max(eff_temp, static_cast<int>(std::lround(ewma_other_c_)));
    if (eff_temp < 0) eff_temp = raw_chassis_c;
    smoothed_temp_c_ = eff_temp;

    // Instantaneous raw thermal emergency override (never delay 92 C CPU/GPU or 52 C chassis IR!).
    int raw_silicon_max = std::max(valid_cpu ? raw_cpu_c : -1, valid_gpu ? raw_gpu_c : -1);
    if (raw_silicon_max >= static_cast<int>(kFanCurveEmergencyTempC)) {
        smoothed_temp_c_ = raw_silicon_max;
        return Update(pts, raw_silicon_max);
    }
    if (valid_ir && raw_chassis_c >= 52) {
        last_pct_ = 100;
        last_trigger_temp_c_ = eff_temp;
        initialized_ = true;
        return 100;
    }

    uint8_t out_pct = Update(pts, eff_temp);

    // Independent chassis IR thermal ramp (42..50 C -> 45%..85% floor) so hot skin
    // still ramps fans even when CPU/GPU sit below their own curve knees.
    if (valid_ir && raw_chassis_c >= 42) {
        double frac = std::clamp(static_cast<double>(raw_chassis_c - 42) / 8.0, 0.0, 1.0);
        uint8_t ir_floor = static_cast<uint8_t>(std::lround(45.0 + frac * 40.0));
        if (ir_floor > out_pct) {
            out_pct = ir_floor;
            last_pct_ = ir_floor;
            last_trigger_temp_c_ = eff_temp;
        }
    }
    return out_pct;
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

namespace {

const ProfileAutoFanTable& GetProfileAutoFanTableRef(ThermalProfile profile) {
    // Modeled directly on HP Khalilah_DRG_N22X4X6.json SwFanControlCustom* tables,
    // stored as static const tables so 2s tray ticks do zero heap allocations.
    static const ProfileAutoFanTable kUnleashed = []() {
        ProfileAutoFanTable t{};
        t.lambda_inc = 0.07;
        t.lambda_dec = 0.50;
        t.allow_zero_rpm_idle = false;
        t.cpu_high_c    = {60, 66, 68, 70, 71, 73, 74, 85, 100};
        t.cpu_low_c     = { 0, 53, 59, 63, 65, 67, 68, 70,  80};
        t.cpu_speed_pct = {40, 44, 48, 52, 58, 67, 75, 85, 100};
        t.gpu_high_c    = {58, 62, 66, 69, 70, 72, 74, 80,  87};
        t.gpu_low_c     = {49, 56, 58, 60, 61, 63, 65, 67,  76};
        t.gpu_speed_pct = {40, 44, 48, 52, 58, 67, 75, 85, 100};
        t.ir_high_c     = {32, 36, 37, 38, 42, 45};
        t.ir_low_c      = { 0, 33, 34, 35, 39, 42};
        t.ir_speed_pct  = {40, 44, 48, 52, 58, 67};
        return t;
    }();

    static const ProfileAutoFanTable kPerformance = []() {
        ProfileAutoFanTable t{};
        t.lambda_inc = 0.07;
        t.lambda_dec = 0.50;
        t.allow_zero_rpm_idle = false;
        t.cpu_high_c    = {60, 66, 68, 70, 72, 76, 82, 90, 100};
        t.cpu_low_c     = { 0, 53, 59, 63, 65, 67, 74, 80,  87};
        t.cpu_speed_pct = {40, 44, 48, 52, 58, 67, 75, 85,  85};
        t.gpu_high_c    = {58, 62, 64, 66, 68, 70, 72, 78,  87};
        t.gpu_low_c     = {49, 56, 58, 60, 61, 63, 65, 67,  76};
        t.gpu_speed_pct = {40, 44, 48, 52, 58, 67, 75, 85,  85};
        t.ir_high_c     = {32, 36, 37, 38, 42, 45};
        t.ir_low_c      = { 0, 33, 34, 35, 39, 42};
        t.ir_speed_pct  = {40, 44, 48, 52, 58, 67};
        return t;
    }();

    static const ProfileAutoFanTable kBalanced = []() {
        ProfileAutoFanTable t{};
        t.lambda_inc = 0.05;
        t.lambda_dec = 0.70;
        t.allow_zero_rpm_idle = true;
        t.cpu_high_c    = {58, 60, 68, 74, 77, 80, 92, 94,  97};
        t.cpu_low_c     = { 0, 51, 54, 63, 69, 72, 75, 83,  88};
        t.cpu_speed_pct = { 0, 40, 44, 48, 52, 58, 60, 67,  67};
        t.gpu_high_c    = {54, 56, 58, 62, 66, 68, 70, 72,  87};
        t.gpu_low_c     = {43, 49, 51, 55, 59, 61, 63, 65,  69};
        t.gpu_speed_pct = { 0, 40, 44, 48, 52, 58, 60, 67,  67};
        t.ir_high_c     = {37, 38, 39, 40, 41, 46};
        t.ir_low_c      = { 0, 35, 36, 37, 38, 42};
        t.ir_speed_pct  = { 0, 40, 44, 48, 52, 58};
        return t;
    }();

    switch (profile) {
        case ThermalProfile::Unleashed:   return kUnleashed;
        case ThermalProfile::Performance: return kPerformance;
        case ThermalProfile::Balanced:
        default:                          return kBalanced;
    }
}

}  // namespace

ProfileAutoFanTable GetProfileAutoFanTable(ThermalProfile profile) {
    return GetProfileAutoFanTableRef(profile);
}

uint8_t StepDualThresholdFan(
    int& step,
    double temp_c,
    const std::vector<int>& high_triggers,
    const std::vector<int>& low_triggers,
    const std::vector<uint8_t>& speeds) {
    if (speeds.empty() || high_triggers.size() != speeds.size() || low_triggers.size() != speeds.size()) {
        return 0;
    }
    const int last = static_cast<int>(speeds.size()) - 1;
    if (step < 0 || step > last) {
        if (temp_c < static_cast<double>(high_triggers.front())) {
            step = 0;
            return speeds.front();
        }
        if (temp_c >= static_cast<double>(high_triggers.back())) {
            step = last;
            return speeds.back();
        }
        for (int i = 0; i < last; ++i) {
            if (temp_c >= static_cast<double>(high_triggers[static_cast<size_t>(i)]) &&
                temp_c < static_cast<double>(high_triggers[static_cast<size_t>(i + 1)])) {
                step = i + 1;
                return speeds[static_cast<size_t>(step)];
            }
        }
        step = 0;
        return speeds.front();
    }

    if (step != 0 && temp_c <= static_cast<double>(low_triggers[static_cast<size_t>(step)])) {
        --step;
    } else if (step != last && temp_c >= static_cast<double>(high_triggers[static_cast<size_t>(step)])) {
        ++step;
    }
    return speeds[static_cast<size_t>(step)];
}

void SwFanController::Reset() {
    has_ewma_cpu_ = false;
    ewma_cpu_c_ = 0.0;
    invalid_cpu_ticks_ = 0;
    cpu_step_ = -1;
    gpu_step_ = -1;
    ir_step_ = -1;
    last_idle_ = false;
    last_pct_ = 0;
    last_driver_ = L"CPU";
    tick_counter_ = 0;
}

SwFanDecision SwFanController::Update(
    ThermalProfile profile,
    const FanTable& table,
    int raw_cpu_c,
    int raw_gpu_c,
    int raw_ir_c,
    bool force_step) {
    const ProfileAutoFanTable& spec = GetProfileAutoFanTableRef(profile);
    const bool valid_cpu = (raw_cpu_c >= 15 && raw_cpu_c <= 115);
    const bool valid_gpu = (raw_gpu_c >= 15 && raw_gpu_c <= 115);
    const bool valid_ir = (raw_ir_c >= 15 && raw_ir_c <= 90);

    // 1. Update CPU EWMA every tick (matches HP SwFanControl.CalculateEWMA / IdleMode).
    if (valid_cpu) {
        invalid_cpu_ticks_ = 0;
        if (!has_ewma_cpu_) {
            ewma_cpu_c_ = static_cast<double>(raw_cpu_c);
            has_ewma_cpu_ = true;
        } else {
            double lam = last_idle_
                             ? 0.10
                             : ((static_cast<double>(raw_cpu_c) >= ewma_cpu_c_) ? spec.lambda_inc : spec.lambda_dec);
            ewma_cpu_c_ = lam * static_cast<double>(raw_cpu_c) + (1.0 - lam) * ewma_cpu_c_;
        }
    } else if (has_ewma_cpu_ && ++invalid_cpu_ticks_ >= 3) {
        has_ewma_cpu_ = false;
        ewma_cpu_c_ = 0.0;
        cpu_step_ = -1;
    }

    // Clear stale step indices when GPU sleeps in Runtime D3 or IR becomes unavailable.
    if (!valid_gpu) gpu_step_ = -1;
    if (!valid_ir) ir_step_ = -1;

    auto pct_to_cpu_lvl = [&](uint8_t pct) -> uint8_t {
        if (pct == 0 || !table.valid()) return 0;
        uint8_t max_lvl = table.MaxFan0Level();
        if (max_lvl == 0) return 0;
        uint8_t min_lvl = std::min<uint8_t>(std::max<uint8_t>(1, table.MinFan0Level()), max_lvl);
        int raw = static_cast<int>(std::lround((static_cast<double>(pct) / 100.0) * static_cast<double>(max_lvl)));
        return static_cast<uint8_t>(std::clamp<int>(raw, static_cast<int>(min_lvl), static_cast<int>(max_lvl)));
    };

    // Fail-safe when zero thermal sensors are readable: never allow 0 RPM blind.
    if (!has_ewma_cpu_ && !valid_gpu && !valid_ir) {
        last_idle_ = false;
        last_pct_ = std::max<uint8_t>(last_pct_, 50u);
        last_driver_ = L"Safety";
        return {last_pct_, pct_to_cpu_lvl(last_pct_), 0, false, L"Safety"};
    }

    const int ewma_int = has_ewma_cpu_ ? static_cast<int>(std::lround(ewma_cpu_c_))
                                       : (valid_gpu ? raw_gpu_c : raw_ir_c);

    // 2. Instantaneous emergency thermal safety override (never delayed by EWMA or cadence).
    if ((valid_cpu && raw_cpu_c >= 95) || (valid_gpu && raw_gpu_c >= 88) || (valid_ir && raw_ir_c >= 54)) {
        last_idle_ = false;
        last_pct_ = 100;
        last_driver_ = L"Safety";
        cpu_step_ = static_cast<int>(spec.cpu_speed_pct.size()) - 1;
        int report_temp = valid_cpu ? std::max(ewma_int, raw_cpu_c) : ewma_int;
        return {100, pct_to_cpu_lvl(100), report_temp, false, L"Safety"};
    }

    // 3. Check Balanced idle-stop mode (0 RPM when cool).
    // Require at least CPU or chassis IR visibility and raw CPU < 80 C so fans never
    // soak at 0 RPM under sudden heavy CPU load or when sensors are missing.
    const bool was_idle = last_idle_;
    if (spec.allow_zero_rpm_idle && (has_ewma_cpu_ || valid_ir)) {
        size_t idx = last_idle_ ? 2u : 1u;
        int cpu_lim = last_idle_ ? spec.cpu_high_c[idx] : spec.cpu_low_c[idx];
        int gpu_lim = last_idle_ ? spec.gpu_high_c[idx] : spec.gpu_low_c[idx];
        int ir_lim = last_idle_ ? spec.ir_high_c[idx] : spec.ir_low_c[idx];
        bool cpu_cool = !has_ewma_cpu_ ||
                        (ewma_cpu_c_ < static_cast<double>(cpu_lim) && (!valid_cpu || raw_cpu_c < 80));
        bool gpu_cool = !valid_gpu || raw_gpu_c < gpu_lim;
        bool ir_cool = !valid_ir || raw_ir_c < ir_lim;
        last_idle_ = (cpu_cool && gpu_cool && ir_cool);
        if (last_idle_) {
            cpu_step_ = 0;
            gpu_step_ = 0;
            ir_step_ = 0;
            last_pct_ = 0;
            last_driver_ = L"Idle";
            return {0, 0, ewma_int, true, L"Idle"};
        }
    } else {
        last_idle_ = false;
    }

    // 4. Evaluate 3 independent dual-threshold curves (matches HP SwFanControl.FanControlTuning).
    // Evaluate immediately on force_step, idle exit, first tick, or every 2nd tick (~4s).
    const bool eval_now = force_step || was_idle ||
                          (cpu_step_ < 0 && gpu_step_ < 0 && ir_step_ < 0) ||
                          (tick_counter_ == 0);
    tick_counter_ = (tick_counter_ + 1) % 2;

    if (eval_now) {
        uint8_t cpu_pct = has_ewma_cpu_
                              ? StepDualThresholdFan(cpu_step_, ewma_cpu_c_, spec.cpu_high_c, spec.cpu_low_c, spec.cpu_speed_pct)
                              : spec.cpu_speed_pct.front();
        uint8_t gpu_pct = valid_gpu
                              ? StepDualThresholdFan(gpu_step_, static_cast<double>(raw_gpu_c), spec.gpu_high_c, spec.gpu_low_c, spec.gpu_speed_pct)
                              : spec.gpu_speed_pct.front();
        uint8_t ir_pct = valid_ir
                             ? StepDualThresholdFan(ir_step_, static_cast<double>(raw_ir_c), spec.ir_high_c, spec.ir_low_c, spec.ir_speed_pct)
                             : spec.ir_speed_pct.front();

        uint8_t best = cpu_pct;
        const wchar_t* drv = L"CPU";
        if (gpu_pct > best) {
            best = gpu_pct;
            drv = L"GPU";
        }
        if (ir_pct > best) {
            best = ir_pct;
            drv = L"IR";
        }
        // If raw CPU >= 80 C forced an early idle exit before EWMA caught up, spin at least step 1.
        if (best == 0 && valid_cpu && raw_cpu_c >= 80 && spec.cpu_speed_pct.size() > 1) {
            best = spec.cpu_speed_pct[1];
            cpu_step_ = std::max(cpu_step_, 1);
            drv = L"CPU";
        }
        last_pct_ = best;
        last_driver_ = drv;
    }

    return {last_pct_, pct_to_cpu_lvl(last_pct_), ewma_int, false, last_driver_};
}

// ============================================================================
// Multi-Profile Custom Fan Curve Bank & JSON Import / Export
// ============================================================================

namespace {

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int need = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                                   nullptr, 0, nullptr, nullptr);
    if (need <= 0) return {};
    std::string out(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                        out.data(), need, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int need = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (need <= 0) return {};
    std::wstring out(static_cast<size_t>(need), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), need);
    return out;
}

std::string JsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char ch : s) {
        if (ch == '"' || ch == '\\') {
            out.push_back('\\');
            out.push_back(static_cast<char>(ch));
        } else if (ch >= 0x20) {
            out.push_back(static_cast<char>(ch));
        }
    }
    return out;
}

void AppendPointsJson(std::ostringstream& oss, const FanCurvePoints& pts, const char* indent) {
    oss << "[\n";
    for (size_t i = 0; i < kFanCurvePointCount; ++i) {
        oss << indent << "  { \"temp_c\": " << static_cast<int>(pts[i].temp_c)
            << ", \"fan_pct\": " << static_cast<int>(pts[i].fan_pct) << " }"
            << (i + 1 < kFanCurvePointCount ? "," : "") << "\n";
    }
    oss << indent << "]";
}

void SkipWs(const std::string& s, size_t& pos) {
    while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\r' || s[pos] == '\n')) {
        ++pos;
    }
}

bool ParseJsonStringAt(const std::string& s, size_t& pos, std::string& out) {
    SkipWs(s, pos);
    if (pos >= s.size() || s[pos] != '"') return false;
    ++pos;
    out.clear();
    while (pos < s.size()) {
        char ch = s[pos++];
        if (ch == '"') return true;
        if (ch == '\\' && pos < s.size()) {
            char esc = s[pos++];
            switch (esc) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'n':  out.push_back(' '); break;
                case 't':  out.push_back(' '); break;
                default:   out.push_back(esc); break;
            }
        } else {
            out.push_back(ch);
        }
    }
    return false;
}

bool ParseJsonIntAt(const std::string& s, size_t& pos, int& out) {
    SkipWs(s, pos);
    if (pos >= s.size()) return false;
    size_t start = pos;
    if (s[pos] == '-') ++pos;
    if (pos >= s.size() || !std::isdigit(static_cast<unsigned char>(s[pos]))) return false;
    while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
    try {
        out = std::stoi(s.substr(start, pos - start));
        return true;
    } catch (...) {
        return false;
    }
}

bool FindMatchingBracket(const std::string& s, size_t open_pos, char open_ch, char close_ch, size_t& close_pos) {
    if (open_pos >= s.size() || s[open_pos] != open_ch) return false;
    int depth = 0;
    bool in_str = false;
    for (size_t i = open_pos; i < s.size(); ++i) {
        char ch = s[i];
        if (in_str) {
            if (ch == '\\' && i + 1 < s.size()) { ++i; continue; }
            if (ch == '"') in_str = false;
            continue;
        }
        if (ch == '"') { in_str = true; continue; }
        if (ch == open_ch) ++depth;
        else if (ch == close_ch) {
            --depth;
            if (depth == 0) {
                close_pos = i;
                return true;
            }
        }
    }
    return false;
}

bool FindKeyInObject(const std::string& obj, const std::string& key, size_t& val_pos) {
    size_t i = 0;
    SkipWs(obj, i);
    if (i >= obj.size() || obj[i] != '{') return false;
    ++i;
    int depth = 1;
    while (i < obj.size() && depth > 0) {
        SkipWs(obj, i);
        if (i >= obj.size()) break;
        if (depth == 1 && obj[i] == '"') {
            std::string k;
            if (!ParseJsonStringAt(obj, i, k)) return false;
            SkipWs(obj, i);
            if (i < obj.size() && obj[i] == ':') {
                ++i;
                SkipWs(obj, i);
                if (k == key) {
                    val_pos = i;
                    return true;
                }
            }
            continue;
        }
        if (obj[i] == '"') {
            std::string skip;
            if (!ParseJsonStringAt(obj, i, skip)) return false;
            continue;
        }
        if (obj[i] == '{' || obj[i] == '[') ++depth;
        else if (obj[i] == '}' || obj[i] == ']') --depth;
        ++i;
    }
    return false;
}

bool ParsePointsArrayJson(const std::string& arr, FanCurvePoints& out) {
    size_t pos = 0;
    SkipWs(arr, pos);
    if (pos >= arr.size() || arr[pos] != '[') return false;
    ++pos;

    size_t count = 0;
    FanCurvePoints pts{};
    while (pos < arr.size() && count < kFanCurvePointCount) {
        SkipWs(arr, pos);
        if (pos >= arr.size() || arr[pos] == ']') break;
        if (arr[pos] == ',') { ++pos; continue; }
        if (arr[pos] != '{') return false;
        size_t end_obj = 0;
        if (!FindMatchingBracket(arr, pos, '{', '}', end_obj)) return false;
        std::string item = arr.substr(pos, end_obj - pos + 1);
        pos = end_obj + 1;

        size_t tp = 0, fp = 0;
        int tval = 0, fval = 0;
        bool has_t = (FindKeyInObject(item, "temp_c", tp) || FindKeyInObject(item, "temp", tp)) &&
                     ParseJsonIntAt(item, tp, tval);
        bool has_f = (FindKeyInObject(item, "fan_pct", fp) || FindKeyInObject(item, "fan", fp) ||
                      FindKeyInObject(item, "pct", fp)) &&
                     ParseJsonIntAt(item, fp, fval);
        if (!has_t || !has_f) return false;
        pts[count].temp_c = static_cast<uint8_t>(std::clamp(tval, 0, 120));
        pts[count].fan_pct = static_cast<uint8_t>(std::clamp(fval, 0, 100));
        ++count;
    }
    if (count != kFanCurvePointCount) return false;
    SanitizeFanCurve(pts);
    out = pts;
    return true;
}

bool ParseProfileObjectJson(const std::string& obj, const std::wstring& fallback_name, FanCurveProfile& out) {
    size_t pts_pos = 0;
    if (!FindKeyInObject(obj, "points", pts_pos)) return false;
    size_t pts_end = 0;
    if (!FindMatchingBracket(obj, pts_pos, '[', ']', pts_end)) return false;
    FanCurvePoints pts{};
    if (!ParsePointsArrayJson(obj.substr(pts_pos, pts_end - pts_pos + 1), pts)) return false;

    std::wstring name = fallback_name;
    size_t name_pos = 0;
    if (FindKeyInObject(obj, "name", name_pos)) {
        std::string utf8_name;
        if (ParseJsonStringAt(obj, name_pos, utf8_name)) {
            name = SanitizeProfileName(Utf8ToWide(utf8_name), fallback_name);
        }
    }
    out.name = std::move(name);
    out.points = pts;
    return true;
}

}  // namespace

FanCurveProfile GetDefaultFanCurveSlot(size_t slot_idx) {
    switch (slot_idx) {
        case 0: return {L"Quiet", GetFanCurvePreset(FanCurvePreset::Quiet)};
        case 1: return {L"Balanced", GetFanCurvePreset(FanCurvePreset::Balanced)};
        case 2: return {L"Gaming", GetFanCurvePreset(FanCurvePreset::Aggressive)};
        case 3:
        default: return {L"Custom", GetFanCurvePreset(FanCurvePreset::Balanced)};
    }
}

FanCurveProfileBank GetDefaultFanCurveBank() {
    FanCurveProfileBank bank{};
    bank.active_slot = 1;
    for (size_t i = 0; i < kFanCurveProfileCount; ++i) {
        bank.slots[i] = GetDefaultFanCurveSlot(i);
    }
    return bank;
}

std::wstring SanitizeProfileName(const std::wstring& raw, const std::wstring& fallback) {
    std::wstring clean;
    clean.reserve(20);
    for (wchar_t ch : raw) {
        if (ch < 0x20 || ch == L'"' || ch == L'\\' || ch == L'=' || ch == L'[' || ch == L']') continue;
        clean.push_back(ch);
        if (clean.size() >= 20) break;
    }
    while (!clean.empty() && clean.front() == L' ') clean.erase(clean.begin());
    while (!clean.empty() && clean.back() == L' ') clean.pop_back();
    return clean.empty() ? fallback : clean;
}

std::string SerializeFanCurveProfileJson(const FanCurveProfile& profile) {
    FanCurvePoints safe = profile.points;
    SanitizeFanCurve(safe);
    std::ostringstream oss;
    oss << "{\n"
        << "  \"format\": \"badomen-fan-curve\",\n"
        << "  \"version\": 1,\n"
        << "  \"name\": \"" << JsonEscape(WideToUtf8(SanitizeProfileName(profile.name, L"Custom"))) << "\",\n"
        << "  \"points\": ";
    AppendPointsJson(oss, safe, "  ");
    oss << "\n}\n";
    return oss.str();
}

std::string SerializeFanCurveBankJson(const FanCurveProfileBank& bank) {
    std::ostringstream oss;
    uint8_t act = (bank.active_slot < kFanCurveProfileCount) ? bank.active_slot : 0u;
    oss << "{\n"
        << "  \"format\": \"badomen-fan-curve-bundle\",\n"
        << "  \"version\": 1,\n"
        << "  \"active_slot\": " << static_cast<int>(act) << ",\n"
        << "  \"profiles\": [\n";
    for (size_t i = 0; i < kFanCurveProfileCount; ++i) {
        FanCurvePoints safe = bank.slots[i].points;
        SanitizeFanCurve(safe);
        std::wstring nm = SanitizeProfileName(bank.slots[i].name, GetDefaultFanCurveSlot(i).name);
        oss << "    {\n"
            << "      \"name\": \"" << JsonEscape(WideToUtf8(nm)) << "\",\n"
            << "      \"points\": ";
        AppendPointsJson(oss, safe, "      ");
        oss << "\n    }" << (i + 1 < kFanCurveProfileCount ? "," : "") << "\n";
    }
    oss << "  ]\n}\n";
    return oss.str();
}

FanCurveImportResult ParseFanCurveImportText(const std::string& utf8_content) {
    FanCurveImportResult res{};
    if (utf8_content.empty()) {
        res.error = L"Import file is empty.";
        return res;
    }

    // Strip optional UTF-8 BOM
    size_t start = 0;
    if (utf8_content.size() >= 3 &&
        static_cast<unsigned char>(utf8_content[0]) == 0xEF &&
        static_cast<unsigned char>(utf8_content[1]) == 0xBB &&
        static_cast<unsigned char>(utf8_content[2]) == 0xBF) {
        start = 3;
    }
    std::string text = utf8_content.substr(start);
    size_t p = 0;
    SkipWs(text, p);
    if (p >= text.size()) {
        res.error = L"Import file is empty.";
        return res;
    }

    // Fallback: compact 5-point string ("40:20,55:35,68:55,78:80,88:100")
    if (text[p] != '{') {
        size_t end = text.find_first_of("\r\n", p);
        std::wstring line = Utf8ToWide(text.substr(p, end == std::string::npos ? std::string::npos : end - p));
        FanCurvePoints pts{};
        if (ParseFanCurve(line, pts)) {
            res.ok = true;
            res.is_bundle = false;
            res.single = {L"Imported", pts};
            return res;
        }
        res.error = L"Invalid fan curve format (expected BadOmen JSON or 5 temp:pct pairs).";
        return res;
    }

    size_t obj_end = 0;
    if (!FindMatchingBracket(text, p, '{', '}', obj_end)) {
        res.error = L"Malformed JSON object (unbalanced braces).";
        return res;
    }
    std::string root = text.substr(p, obj_end - p + 1);

    // Check for multi-profile bundle first ("profiles": [ ... ])
    size_t profs_pos = 0;
    if (FindKeyInObject(root, "profiles", profs_pos)) {
        size_t profs_end = 0;
        if (!FindMatchingBracket(root, profs_pos, '[', ']', profs_end)) {
            res.error = L"Malformed JSON 'profiles' array.";
            return res;
        }
        std::string arr = root.substr(profs_pos, profs_end - profs_pos + 1);
        FanCurveProfileBank bank = GetDefaultFanCurveBank();
        size_t idx = 0;
        size_t ap = 1;
        while (ap < arr.size() && idx < kFanCurveProfileCount) {
            SkipWs(arr, ap);
            if (ap >= arr.size() || arr[ap] == ']') break;
            if (arr[ap] == ',') { ++ap; continue; }
            if (arr[ap] != '{') {
                res.error = L"Invalid profile entry inside 'profiles' array.";
                return res;
            }
            size_t item_end = 0;
            if (!FindMatchingBracket(arr, ap, '{', '}', item_end)) {
                res.error = L"Unclosed profile object inside 'profiles' array.";
                return res;
            }
            FanCurveProfile prof{};
            if (!ParseProfileObjectJson(arr.substr(ap, item_end - ap + 1),
                                        GetDefaultFanCurveSlot(idx).name, prof)) {
                res.error = L"Profile " + std::to_wstring(idx + 1) + L" has invalid 5-point curve data.";
                return res;
            }
            bank.slots[idx++] = std::move(prof);
            ap = item_end + 1;
        }
        if (idx == 0) {
            res.error = L"No valid fan curve profiles found in bundle.";
            return res;
        }
        size_t act_pos = 0;
        int act_val = 0;
        if (FindKeyInObject(root, "active_slot", act_pos) && ParseJsonIntAt(root, act_pos, act_val)) {
            bank.active_slot = static_cast<uint8_t>(
                std::clamp<int>(act_val, 0, static_cast<int>(kFanCurveProfileCount - 1)));
        }
        res.ok = true;
        res.is_bundle = (idx > 1);
        res.bundle = bank;
        res.single = bank.slots[0];
        return res;
    }

    // Single-profile JSON ("name" + "points")
    FanCurveProfile single{};
    if (ParseProfileObjectJson(root, L"Imported", single)) {
        res.ok = true;
        res.is_bundle = false;
        res.single = std::move(single);
        return res;
    }

    res.error = L"JSON missing valid 5-point 'points' array.";
    return res;
}

bool ExportFanCurveFile(const std::wstring& path, const std::string& utf8_content, std::wstring& err) {
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) {
        err = L"Failed to open file for writing (error " + std::to_wstring(GetLastError()) + L").";
        return false;
    }
    DWORD written = 0;
    BOOL ok = WriteFile(hf, utf8_content.data(), static_cast<DWORD>(utf8_content.size()), &written, nullptr);
    CloseHandle(hf);
    if (!ok || written != utf8_content.size()) {
        err = L"Failed to write fan curve file.";
        return false;
    }
    return true;
}

bool ImportFanCurveFile(const std::wstring& path, FanCurveImportResult& out, std::wstring& err) {
    out = FanCurveImportResult{};
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) {
        err = L"Could not open file '" + path + L"'.";
        return false;
    }
    LARGE_INTEGER fsz{};
    if (!GetFileSizeEx(hf, &fsz) || fsz.QuadPart <= 0 || fsz.QuadPart > 65536) {
        CloseHandle(hf);
        err = L"Fan curve file is empty or exceeds 64 KB limit.";
        return false;
    }
    std::string buf(static_cast<size_t>(fsz.QuadPart), '\0');
    DWORD got = 0;
    BOOL ok = ReadFile(hf, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr);
    CloseHandle(hf);
    if (!ok || got == 0) {
        err = L"Failed to read fan curve file.";
        return false;
    }
    buf.resize(got);
    out = ParseFanCurveImportText(buf);
    if (!out.ok) {
        err = out.error;
        return false;
    }
    return true;
}

}  // namespace badomen
