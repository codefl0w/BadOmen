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
    has_ewma_cpu_ = false;
    ewma_cpu_c_ = 0.0;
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
        if (!has_ewma_cpu_) {
            ewma_cpu_c_ = static_cast<double>(raw_cpu_c);
            has_ewma_cpu_ = true;
        } else {
            double alpha = (static_cast<double>(raw_cpu_c) > ewma_cpu_c_) ? 0.08 : 0.45;
            ewma_cpu_c_ = alpha * static_cast<double>(raw_cpu_c) + (1.0 - alpha) * ewma_cpu_c_;
        }
    }

    // Fast EWMA on GPU temp (high thermal mass, minimal micro-spikes).
    if (valid_gpu) {
        if (!has_ewma_other_) {
            ewma_other_c_ = static_cast<double>(raw_gpu_c);
            has_ewma_other_ = true;
        } else {
            constexpr double kAlphaGpu = 0.60;
            ewma_other_c_ = kAlphaGpu * static_cast<double>(raw_gpu_c) + (1.0 - kAlphaGpu) * ewma_other_c_;
        }
    }

    int eff_temp = -1;
    if (has_ewma_cpu_) eff_temp = std::max(eff_temp, static_cast<int>(std::lround(ewma_cpu_c_)));
    if (has_ewma_other_) eff_temp = std::max(eff_temp, static_cast<int>(std::lround(ewma_other_c_)));
    if (eff_temp < 0) eff_temp = valid_ir ? raw_chassis_c : 50;
    smoothed_temp_c_ = eff_temp;

    // Instantaneous raw thermal emergency override (never delay 92 C CPU/GPU or 52 C chassis IR!).
    int raw_silicon_max = std::max(valid_cpu ? raw_cpu_c : -1, valid_gpu ? raw_gpu_c : -1);
    if (raw_silicon_max >= static_cast<int>(kFanCurveEmergencyTempC)) {
        smoothed_temp_c_ = raw_silicon_max;
        return Update(pts, raw_silicon_max);
    }
    if (valid_ir && raw_chassis_c >= 52) {
        last_pct_ = 100;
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

ProfileAutoFanTable GetProfileAutoFanTable(ThermalProfile profile) {
    // Modeled directly on HP Khalilah_DRG_N22X4X6.json SwFanControlCustom* tables,
    // stored as % of BIOS FanTable::MaxFan0Level so they scale generically across
    // any OMEN/Victus laptop while reproducing exact 100-RPM steps on 4800-RPM fans.
    ProfileAutoFanTable t{};
    switch (profile) {
        case ThermalProfile::Unleashed:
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

        case ThermalProfile::Performance:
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

        case ThermalProfile::Balanced:
        default:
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
    }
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
    ProfileAutoFanTable spec = GetProfileAutoFanTable(profile);
    const bool valid_cpu = (raw_cpu_c >= 15 && raw_cpu_c <= 115);
    const bool valid_gpu = (raw_gpu_c >= 15 && raw_gpu_c <= 115);
    const bool valid_ir = (raw_ir_c >= 15 && raw_ir_c <= 90);

    // 1. Update CPU EWMA every tick (matches HP SwFanControl.CalculateEWMA / IdleMode).
    if (valid_cpu) {
        if (!has_ewma_cpu_) {
            ewma_cpu_c_ = static_cast<double>(raw_cpu_c);
            has_ewma_cpu_ = true;
        } else {
            double lam = last_idle_
                             ? 0.10
                             : ((static_cast<double>(raw_cpu_c) >= ewma_cpu_c_) ? spec.lambda_inc : spec.lambda_dec);
            ewma_cpu_c_ = lam * static_cast<double>(raw_cpu_c) + (1.0 - lam) * ewma_cpu_c_;
        }
    }

    const int ewma_int = has_ewma_cpu_ ? static_cast<int>(std::lround(ewma_cpu_c_))
                                       : (valid_gpu ? raw_gpu_c : (valid_ir ? raw_ir_c : 50));

    auto pct_to_cpu_lvl = [&](uint8_t pct) -> uint8_t {
        if (pct == 0 || !table.valid()) return 0;
        uint8_t max_lvl = table.MaxFan0Level();
        uint8_t min_lvl = std::max<uint8_t>(1, table.MinFan0Level());
        int raw = static_cast<int>(std::lround((static_cast<double>(pct) / 100.0) * static_cast<double>(max_lvl)));
        return static_cast<uint8_t>(std::clamp<int>(raw, min_lvl, max_lvl));
    };

    // 2. Instantaneous emergency thermal safety override (never delayed by EWMA or cadence).
    if ((valid_cpu && raw_cpu_c >= 95) || (valid_gpu && raw_gpu_c >= 88) || (valid_ir && raw_ir_c >= 54)) {
        last_idle_ = false;
        last_pct_ = 100;
        last_driver_ = L"Safety";
        cpu_step_ = static_cast<int>(spec.cpu_speed_pct.size()) - 1;
        return {100, pct_to_cpu_lvl(100), std::max(ewma_int, raw_cpu_c), false, L"Safety"};
    }

    // 3. Check Balanced idle-stop mode (matches HP SwFanControl.IsIdleMode: 0 RPM when all 3 sensors cool).
    if (spec.allow_zero_rpm_idle) {
        size_t idx = last_idle_ ? 2u : 1u;
        int cpu_lim = last_idle_ ? spec.cpu_high_c[idx] : spec.cpu_low_c[idx];
        int gpu_lim = last_idle_ ? spec.gpu_high_c[idx] : spec.gpu_low_c[idx];
        int ir_lim = last_idle_ ? spec.ir_high_c[idx] : spec.ir_low_c[idx];
        bool cpu_cool = !has_ewma_cpu_ || ewma_cpu_c_ < static_cast<double>(cpu_lim);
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
    // On BadOmen's 2s loop, stepping every 2nd tick (~4s) or immediately on force_step / uninitialized
    // gives crisp responsiveness without hunting.
    const bool eval_now = force_step || (cpu_step_ < 0 && gpu_step_ < 0 && ir_step_ < 0) || (tick_counter_ == 0);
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
        last_pct_ = best;
        last_driver_ = drv;
    }

    return {last_pct_, pct_to_cpu_lvl(last_pct_), ewma_int, false, last_driver_};
}

}  // namespace badomen
