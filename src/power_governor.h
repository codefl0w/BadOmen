#pragma once

#include "omen_hw.h"

#include <cstdint>
#include <string>

namespace badomen {

// User-configurable Adaptive Power Governor settings (persisted in config.ini).
struct AdaptivePowerConfig {
    bool enabled = true;
    uint8_t unleashed_surface_temp_c = 54;  // 42..54 C (matches HP Unleashed Surface Temp slider)
    uint8_t max_battery_drain_pct = 20;     // 10..40 % allowance (battery floor = 100 - value)

    bool operator==(const AdaptivePowerConfig&) const = default;
};

enum class PowerClipReason : uint8_t {
    None = 0,
    IrSurface = 1,
    BatteryDrain = 2,
    PchThermal = 3,
    GpuPowerShare = 4,
    CpuThermal = 5,
    LowWattageAdapter = 6,
    VrmThermal = 7,
};

const wchar_t* PowerClipReasonName(PowerClipReason reason);

struct AdaptivePowerInputs {
    ThermalProfile profile = ThermalProfile::Balanced;
    bool on_ac_power = true;
    bool low_wattage_adapter = false;
    bool max_fan_on = false;
    bool manual_pl_override = false;
    uint16_t manual_pl1_watts = 80;
    uint16_t shipping_adapter_watts = 230;
    int live_adapter_watts = 0;
    bool two_byte_pl_supported = false;
    uint8_t default_concurrent_tdp = 0;
    bool is_intel = false;
    uint8_t default_pl4_watts = 0;

    int cpu_temp_c = -1;
    int gpu_temp_c = -1;
    int gpu_util_pct = -1;
    double gpu_power_watts = -1.0;
    int ir_temp_c = -1;
    int pch_temp_c = -1;
    int vrm_temp_c = -1;
    int battery_pct = -1;
    bool bios_throttling = false;
};

struct AdaptivePowerActions {
    bool write_pl1 = false;
    uint16_t pl1_watts = 0;
    uint16_t pl2_watts = 0;

    bool write_gpu_power = false;
    GpuPowerState gpu_power{};
    uint8_t reassert_tpp_watts = 0;

    bool write_pl4 = false;
    uint16_t pl4_watts = 0;

    PowerClipReason clip_reason = PowerClipReason::None;
    uint16_t active_pl1_watts = 0;
    uint16_t upper_bound_watts = 0;
    uint16_t lower_bound_watts = 0;
    bool ir_clipped = false;
    bool battery_drain_clipped = false;
    bool pch_overheating = false;
    bool vrm_overheating = false;
};

// Closed-loop AC power & thermal governor modeled directly on HP AdaptivePowerControlV1:
// - IR chassis surface-temp governor (steps PL1 down, disables PPAB / lowers GPS, restores on cool-down)
// - Dynamic CPU/GPU power sharing using EWMA GPU power + PSU headroom
// - Hybrid battery-drain guard during heavy AC gaming
// - PCH & Intel VRM overheat caps + sustained CPU thermal throttling PL1 step-down
class AdaptivePowerGovernor {
public:
    void Reset(
        ThermalProfile profile,
        uint16_t applied_pl1_watts,
        uint16_t applied_pl2_watts,
        const GpuPowerState& applied_gpu_power);

    void NotifyManualPowerLimits(uint16_t pl1_watts, uint16_t pl2_watts);
    void NotifyExternalGpuPower(const GpuPowerState& gp);

    // Evaluates one governor tick (called on the existing 2s telemetry loop; zero extra threads).
    AdaptivePowerActions Step(
        const AdaptivePowerConfig& cfg,
        const AdaptivePowerInputs& in,
        bool force_ir_check = false);

    uint16_t ActivePl1Watts() const { return current_pl1_watts_; }
    PowerClipReason LastClipReason() const { return last_clip_reason_; }
    double EwmaGpuPowerWatts() const { return ewma_gpu_w_; }
    bool IsBatteryDraining() const { return is_battery_draining_; }

private:
    bool initialized_ = false;
    uint16_t current_pl1_watts_ = 55;
    uint16_t current_pl2_watts_ = 75;
    uint16_t last_written_pl1_ = 0;
    GpuPowerState last_written_gpu_{};
    bool has_written_gpu_ = false;
    GpuPowerState user_base_gp_{};
    bool has_user_base_gp_ = false;
    GpuPowerState ir_clipped_gp_{};
    bool has_ir_clipped_gp_ = false;
    uint16_t last_written_pl4_ = 0;
    bool has_written_pl4_ = false;

    bool has_ewma_gpu_ = false;
    double ewma_gpu_w_ = 0.0;

    int prev_battery_pct_ = -1;
    bool is_battery_draining_ = false;

    int last_ir_temp_c_ = -1;
    bool ir_handled_ = false;
    bool pch_overheating_ = false;
    bool vrm_overheating_ = false;
    int consec_throttle_ticks_ = 0;
    bool cpu_throttle_active_ = false;
    uint32_t tick_count_ = 0;
    PowerClipReason last_clip_reason_ = PowerClipReason::None;
};

}  // namespace badomen
