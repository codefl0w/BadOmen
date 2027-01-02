// Be the light of your own path, what you gave me
// After the smoke clears, you'll see the spring for yourself
// Let go of the past and be the best for yourself
// I will always be proud of you no matter what
// My honey, my everything

#include "power_governor.h"

#include <algorithm>
#include <cmath>

namespace badomen {

namespace {

bool GpuPowerEqual(const GpuPowerState& a, const GpuPowerState& b) {
    return a.ctgp == b.ctgp && a.ppab == b.ppab && a.dstate == b.dstate && a.gps == b.gps;
}

}  // namespace

const wchar_t* PowerClipReasonName(PowerClipReason reason) {
    switch (reason) {
        case PowerClipReason::IrSurface:         return L"IR Surface Limit";
        case PowerClipReason::BatteryDrain:      return L"Battery Drain Guard";
        case PowerClipReason::PchThermal:        return L"PCH Thermal Limit";
        case PowerClipReason::GpuPowerShare:     return L"GPU Power Share";
        case PowerClipReason::CpuThermal:        return L"CPU Thermal Clip";
        case PowerClipReason::LowWattageAdapter: return L"Low-Wattage PSU";
        case PowerClipReason::VrmThermal:        return L"VRM PL4 Cap";
        default:                                 return L"Nominal";
    }
}

void AdaptivePowerGovernor::Reset(
    ThermalProfile profile,
    uint16_t applied_pl1_watts,
    uint16_t applied_pl2_watts,
    const GpuPowerState& applied_gpu_power) {
    (void)profile;
    initialized_ = true;
    current_pl1_watts_ = applied_pl1_watts;
    current_pl2_watts_ = applied_pl2_watts;
    last_written_pl1_ = applied_pl1_watts;
    last_written_gpu_ = applied_gpu_power;
    has_written_gpu_ = true;
    user_base_gp_ = applied_gpu_power;
    has_user_base_gp_ = true;
    ir_clipped_gp_ = {};
    has_ir_clipped_gp_ = false;
    last_written_pl4_ = 0;
    has_written_pl4_ = false;
    has_ewma_gpu_ = false;
    ewma_gpu_w_ = 0.0;
    prev_battery_pct_ = -1;
    is_battery_draining_ = false;
    last_ir_temp_c_ = -1;
    ir_handled_ = false;
    pch_overheating_ = false;
    vrm_overheating_ = false;
    consec_throttle_ticks_ = 0;
    cpu_throttle_active_ = false;
    tick_count_ = 0;
    last_clip_reason_ = PowerClipReason::None;
}

void AdaptivePowerGovernor::NotifyManualPowerLimits(uint16_t pl1_watts, uint16_t pl2_watts) {
    initialized_ = true;
    current_pl1_watts_ = pl1_watts;
    current_pl2_watts_ = pl2_watts;
    last_written_pl1_ = pl1_watts;
    consec_throttle_ticks_ = 0;
    cpu_throttle_active_ = false;
}

void AdaptivePowerGovernor::NotifyExternalGpuPower(const GpuPowerState& gp) {
    user_base_gp_ = gp;
    has_user_base_gp_ = true;
    last_written_gpu_ = gp;
    has_written_gpu_ = true;
    has_ir_clipped_gp_ = false;
}

AdaptivePowerActions AdaptivePowerGovernor::Step(
    const AdaptivePowerConfig& cfg,
    const AdaptivePowerInputs& in,
    bool force_ir_check) {
    AdaptivePowerActions act{};

    // Track battery drain transition cleanly across AC/DC switches.
    if (!in.on_ac_power || in.battery_pct < 0 || in.battery_pct > 100) {
        is_battery_draining_ = false;
        prev_battery_pct_ = (in.battery_pct >= 0 && in.battery_pct <= 100) ? in.battery_pct : -1;
    } else if (prev_battery_pct_ < 0) {
        prev_battery_pct_ = in.battery_pct;
        is_battery_draining_ = false;
    } else {
        // Matches HP Entry.PowerEvent battery drain hysteresis.
        is_battery_draining_ = is_battery_draining_
                                   ? (prev_battery_pct_ >= in.battery_pct)
                                   : (prev_battery_pct_ > in.battery_pct);
        prev_battery_pct_ = in.battery_pct;
    }

    // Governor only runs on AC in active profiles (Balanced / Performance / Unleashed).
    const bool active_profile =
        (in.profile == ThermalProfile::Balanced ||
         in.profile == ThermalProfile::Performance ||
         in.profile == ThermalProfile::Unleashed);
    if (!cfg.enabled || !in.on_ac_power || !active_profile) {
        ir_handled_ = false;
        has_ir_clipped_gp_ = false;
        last_ir_temp_c_ = -1;
        has_ewma_gpu_ = false;
        ewma_gpu_w_ = 0.0;
        pch_overheating_ = false;
        vrm_overheating_ = false;
        consec_throttle_ticks_ = 0;
        cpu_throttle_active_ = false;
        last_clip_reason_ = PowerClipReason::None;
        act.active_pl1_watts = current_pl1_watts_;
        return act;
    }

    const uint16_t effective_psu =
        (in.live_adapter_watts >= 60) ? static_cast<uint16_t>(in.live_adapter_watts)
                                      : in.shipping_adapter_watts;
    const ProfilePowerTarget base = ProfilePowerDefaults(
        in.profile, effective_psu, in.two_byte_pl_supported, in.default_concurrent_tdp);
    const GpuPowerState base_gp = GpuPowerForProfile(in.profile);

    // Lower bound matches HP Khalilah 8E35 (45 W on 190W+ class, 30 W on compact laptops).
    uint16_t lower_bound = (effective_psu >= 190 || effective_psu == 0) ? 45u : 30u;
    if (lower_bound > base.pl1_watts) lower_bound = base.pl1_watts;

    uint16_t upper_bound =
        (in.manual_pl_override && in.profile == ThermalProfile::Unleashed && in.manual_pl1_watts >= 15)
            ? in.manual_pl1_watts
            : base.pl1_watts;
    if (upper_bound < lower_bound) lower_bound = upper_bound;

    if (!initialized_) {
        Reset(in.profile, upper_bound, base.pl2_watts, base_gp);
    }

    // 1. Update EWMA GPU power (alpha = 0.10, matching HP SwFanControl.CalculateEWMA).
    // Clear stale gaming wattage immediately when Hybrid/Optimus dGPU enters Runtime D3 sleep.
    if (in.gpu_power_watts >= 0.0 && in.gpu_power_watts <= 400.0) {
        if (!has_ewma_gpu_) {
            ewma_gpu_w_ = in.gpu_power_watts;
            has_ewma_gpu_ = true;
        } else {
            constexpr double kAlphaGpuPwr = 0.10;
            ewma_gpu_w_ = kAlphaGpuPwr * in.gpu_power_watts + (1.0 - kAlphaGpuPwr) * ewma_gpu_w_;
        }
    } else if (in.gpu_power_watts < 0.0) {
        has_ewma_gpu_ = false;
        ewma_gpu_w_ = 0.0;
    }

    ++tick_count_;
    const GpuPowerState nominal_gp = has_user_base_gp_ ? user_base_gp_ : base_gp;
    GpuPowerState desired_gp = (ir_handled_ && has_ir_clipped_gp_) ? ir_clipped_gp_ : nominal_gp;
    bool gpu_share_clipped = false;

    // 2. Compute dynamic PL1 upper bound (Low-Wattage PSU, GPU power sharing, PCH overheat).
    if (in.low_wattage_adapter) {
        upper_bound = lower_bound;
        desired_gp = {false, false, 1, 87};
    } else {
        if (effective_psu >= 120 && has_ewma_gpu_ && ewma_gpu_w_ > 15.0) {
            // Reserve ~35W platform overhead + 1.15x smoothed GPU draw from adapter headroom.
            int dyn_cap = static_cast<int>(
                std::floor(static_cast<double>(effective_psu) - 35.0 - ewma_gpu_w_ * 1.15));
            if (dyn_cap < static_cast<int>(upper_bound)) {
                upper_bound = static_cast<uint16_t>(std::max<int>(lower_bound, dyn_cap));
                gpu_share_clipped = true;
            }
        }
        // Gaming GPU usage cap on Balanced (matches HP NbPL1UpperBoundGaming).
        if (in.gpu_util_pct > 30 && in.profile == ThermalProfile::Balanced) {
            uint16_t gaming_cap = static_cast<uint16_t>(std::min<int>(upper_bound, lower_bound + 10));
            if (gaming_cap < upper_bound) {
                upper_bound = gaming_cap;
                gpu_share_clipped = true;
            }
        }
    }

    // 3. PCH overheat cap (matches HP PowerControlBase.ApplyPchOverheatPowerLimit).
    if (in.pch_temp_c >= 15 && in.pch_temp_c <= 125) {
        if (!pch_overheating_ && in.pch_temp_c > 90) {
            pch_overheating_ = true;
        } else if (pch_overheating_ && in.pch_temp_c <= 85) {
            pch_overheating_ = false;
        }
    }
    if (pch_overheating_) {
        uint16_t pch_cap = (in.default_concurrent_tdp >= 25) ? in.default_concurrent_tdp : lower_bound;
        uint16_t clamped = std::max<uint16_t>(lower_bound, std::min<uint16_t>(upper_bound, pch_cap));
        if (clamped < upper_bound) {
            upper_bound = clamped;
        }
    }

    int target_pl1 = static_cast<int>(current_pl1_watts_);

    // 4. IR Surface-Temp Governor (matches HP AdaptivePowerControlV1.CheckIfHandledByIrSensorV1).
    int ir_overheat = 55;
    int ir_pl1_thresh = 54;
    int ir_release = 47;
    if (in.profile == ThermalProfile::Balanced) {
        ir_overheat = 55;
        ir_pl1_thresh = 52;
        ir_release = 45;
    } else if (in.profile == ThermalProfile::Unleashed) {
        int surf = std::clamp<int>(cfg.unleashed_surface_temp_c, 42, 54);
        ir_overheat = surf;
        ir_pl1_thresh = surf;
        ir_release = surf - 7;
    }

    const bool valid_ir = (in.ir_temp_c >= 15 && in.ir_temp_c <= 95);
    const bool run_ir_cycle =
        valid_ir && (force_ir_check || (tick_count_ % 15 == 1) || in.ir_temp_c >= ir_overheat + 2);
    if (run_ir_cycle) {
        int ir_delta = (last_ir_temp_c_ > 0) ? (in.ir_temp_c - last_ir_temp_c_) : 0;
        last_ir_temp_c_ = in.ir_temp_c;

        if (in.ir_temp_c >= ir_overheat) {
            ir_handled_ = true;
            target_pl1 -= 5;
            if (!in.low_wattage_adapter) {
                if (in.profile == ThermalProfile::Balanced) {
                    ir_clipped_gp_ = {false, false, 1, 78};  // GpsMinTemperature = 78 C
                    has_ir_clipped_gp_ = true;
                    desired_gp = ir_clipped_gp_;
                } else if (!in.max_fan_on) {
                    // Matches HP PpabOffWhenIrOverheat on Performance / Unleashed.
                    ir_clipped_gp_ = {nominal_gp.ctgp, false, 1, 87};
                    has_ir_clipped_gp_ = true;
                    desired_gp = ir_clipped_gp_;
                }
            }
        } else if (in.ir_temp_c >= ir_pl1_thresh && ir_delta > 0) {
            ir_handled_ = true;
            int steps = std::min(3, ir_delta);
            target_pl1 -= steps * 5;
        } else if (ir_handled_ && in.ir_temp_c <= ir_release) {
            ir_handled_ = false;
            has_ir_clipped_gp_ = false;
            if (!in.low_wattage_adapter) {
                desired_gp = nominal_gp;
            }
        } else if (ir_handled_ && in.ir_temp_c > ir_release && ir_delta <= 0) {
            target_pl1 += 1;
        }
    }

    // 5. Hybrid Battery-Drain Guard (matches HP ProcessBatteryDrain_DecreasePL1).
    const int min_batt_pct = 100 - std::clamp<int>(cfg.max_battery_drain_pct, 10, 40);
    bool batt_clip = false;
    bool batt_hold = false;
    if (in.gpu_util_pct > 30 && is_battery_draining_ && in.battery_pct >= 0) {
        if (in.battery_pct < min_batt_pct) {
            batt_clip = true;
            target_pl1 -= 1;
        } else if (in.battery_pct < min_batt_pct + 3) {
            batt_hold = true;
        }
    }

    // 6. Sustained CPU Thermal Throttling Step-Down & Cool Recovery.
    const int throttle_temp_c = (in.profile == ThermalProfile::Balanced) ? 95 : 103;
    const bool is_throttling =
        in.bios_throttling || (in.cpu_temp_c >= throttle_temp_c && in.cpu_temp_c <= 115);
    if (is_throttling) {
        ++consec_throttle_ticks_;
    } else {
        consec_throttle_ticks_ = 0;
        cpu_throttle_active_ = false;
    }

    if (!batt_clip && consec_throttle_ticks_ >= 3) {
        target_pl1 -= 1;
        consec_throttle_ticks_ = 0;
        cpu_throttle_active_ = true;
    } else if (!ir_handled_ && !batt_clip && !batt_hold && !is_throttling && (tick_count_ % 15 == 0)) {
        if (target_pl1 < static_cast<int>(upper_bound)) {
            int inc = (in.cpu_temp_c > 0 && in.cpu_temp_c < 85) ? 5 : 1;
            target_pl1 += inc;
        }
    }

    // Clamp final PL1 cleanly to [lower_bound, upper_bound].
    target_pl1 = std::clamp<int>(target_pl1, lower_bound, upper_bound);
    current_pl1_watts_ = static_cast<uint16_t>(target_pl1);

    // 7. Intel VRM Overheat PL4 Protection (matches HP ProcessPL4).
    // Only engage when default_pl4_watts > 110 W so a cap actually reduces PL4.
    if (in.is_intel && in.default_pl4_watts > 110 && in.vrm_temp_c >= 15 && in.vrm_temp_c <= 130) {
        if (!vrm_overheating_ && in.vrm_temp_c > 95) {
            vrm_overheating_ = true;
        } else if (vrm_overheating_ && in.vrm_temp_c <= 88) {
            vrm_overheating_ = false;
        }
        uint16_t desired_pl4 = vrm_overheating_
                                   ? 110u
                                   : static_cast<uint16_t>(in.default_pl4_watts);
        if ((vrm_overheating_ && (!has_written_pl4_ || desired_pl4 != last_written_pl4_)) ||
            (!vrm_overheating_ && has_written_pl4_ && desired_pl4 != last_written_pl4_)) {
            act.write_pl4 = true;
            act.pl4_watts = desired_pl4;
            last_written_pl4_ = desired_pl4;
            has_written_pl4_ = true;
        }
    }

    // 8. Emit minimal change-only BIOS writes.
    if (current_pl1_watts_ != last_written_pl1_) {
        act.write_pl1 = true;
        act.pl1_watts = current_pl1_watts_;
        uint16_t eff_pl2 = current_pl2_watts_;
        if (in.low_wattage_adapter || !in.manual_pl_override) {
            eff_pl2 = std::min<uint16_t>(eff_pl2, base.pl2_watts);
        }
        act.pl2_watts = std::max<uint16_t>(current_pl1_watts_, eff_pl2);
        last_written_pl1_ = current_pl1_watts_;
    }

    if (!has_written_gpu_ || !GpuPowerEqual(desired_gp, last_written_gpu_)) {
        act.write_gpu_power = true;
        act.gpu_power = desired_gp;
        if (!in.low_wattage_adapter && desired_gp.ppab &&
            (in.profile == ThermalProfile::Performance || in.profile == ThermalProfile::Unleashed)) {
            act.reassert_tpp_watts = base.concurrent_tdp;
        }
        last_written_gpu_ = desired_gp;
        has_written_gpu_ = true;
    }

    // 9. Determine highest-priority visible clip reason for UI status badge.
    PowerClipReason reason = PowerClipReason::None;
    if (in.low_wattage_adapter) {
        reason = PowerClipReason::LowWattageAdapter;
    } else if (ir_handled_) {
        reason = PowerClipReason::IrSurface;
    } else if (batt_clip) {
        reason = PowerClipReason::BatteryDrain;
    } else if (pch_overheating_) {
        reason = PowerClipReason::PchThermal;
    } else if (vrm_overheating_) {
        reason = PowerClipReason::VrmThermal;
    } else if (cpu_throttle_active_) {
        reason = PowerClipReason::CpuThermal;
    } else if (gpu_share_clipped) {
        reason = PowerClipReason::GpuPowerShare;
    }
    last_clip_reason_ = reason;

    act.clip_reason = reason;
    act.active_pl1_watts = current_pl1_watts_;
    act.upper_bound_watts = upper_bound;
    act.lower_bound_watts = lower_bound;
    act.ir_clipped = ir_handled_;
    act.battery_drain_clipped = batt_clip;
    act.pch_overheating = pch_overheating_;
    act.vrm_overheating = vrm_overheating_;
    return act;
}

}  // namespace badomen
