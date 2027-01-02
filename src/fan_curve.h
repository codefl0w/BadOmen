#pragma once

#include "omen_hw.h"

#include <array>
#include <cstdint>
#include <string>

namespace badomen {

constexpr size_t kFanCurvePointCount = 5;
constexpr size_t kFanCurveProfileCount = 4;
constexpr uint8_t kFanCurveMinTempC = 30;
constexpr uint8_t kFanCurveMaxTempC = 95;
constexpr uint8_t kFanCurveMinTempGapC = 4;

// Hard safety thermal floors so a misconfigured user curve can never overheat hardware.
constexpr uint8_t kFanCurveHighSafetyTempC = 86;
constexpr uint8_t kFanCurveHighSafetyMinPct = 75;
constexpr uint8_t kFanCurveEmergencyTempC = 92;

struct FanCurvePoint {
    uint8_t temp_c = 50;
    uint8_t fan_pct = 50;

    bool operator==(const FanCurvePoint&) const = default;
};

using FanCurvePoints = std::array<FanCurvePoint, kFanCurvePointCount>;

enum class FanCurvePreset : uint8_t {
    Quiet = 0,
    Balanced = 1,
    Aggressive = 2,
    Custom = 3,
};

const wchar_t* FanCurvePresetName(FanCurvePreset preset);

// Returns built-in default 5-point curves.
FanCurvePoints GetFanCurvePreset(FanCurvePreset preset);

// Returns HP-inspired per-profile adaptive fan curves used on sw_fan_control_supported
// laptops when running in Auto fan mode on AC power (Balanced=cool/quiet, Perf=active, Unleashed=fast).
FanCurvePoints GetProfileAutoFanCurve(ThermalProfile profile);

// Detects whether a curve matches a built-in preset (otherwise Custom).
FanCurvePreset DetectFanCurvePreset(const FanCurvePoints& pts);

// Enforces valid ranges, strictly increasing temperatures (>= 4 C spacing),
// and monotonically non-decreasing fan percentages.
void SanitizeFanCurve(FanCurvePoints& pts);

// Moves a single dragged control point while keeping neighbor bounds and monotonicity valid.
void MoveFanCurvePoint(FanCurvePoints& pts, size_t idx, uint8_t new_temp_c, uint8_t new_fan_pct);

// Linearly interpolates fan percentage for a given temperature with hard thermal safety floors.
uint8_t EvaluateFanCurveRaw(const FanCurvePoints& pts, int temp_c);

// INI serialization helpers ("40:20,55:35,68:55,78:80,88:100").
std::wstring FormatFanCurve(const FanCurvePoints& pts);
bool ParseFanCurve(const std::wstring& text, FanCurvePoints& out);

// Multi-profile custom fan curve bank (4 named editable slots) + JSON import/export.
struct FanCurveProfile {
    std::wstring name;
    FanCurvePoints points = GetFanCurvePreset(FanCurvePreset::Balanced);

    bool operator==(const FanCurveProfile&) const = default;
};

struct FanCurveProfileBank {
    uint8_t active_slot = 1;  // 0..3
    std::array<FanCurveProfile, kFanCurveProfileCount> slots{};

    FanCurveProfile& Active() {
        return slots[active_slot < kFanCurveProfileCount ? active_slot : 0];
    }
    const FanCurveProfile& Active() const {
        return slots[active_slot < kFanCurveProfileCount ? active_slot : 0];
    }
};

struct FanCurveImportResult {
    bool ok = false;
    bool is_bundle = false;  // true if JSON contained multiple "profiles" slots
    FanCurveProfile single{};
    FanCurveProfileBank bundle{};
    std::wstring error;
};

FanCurveProfile GetDefaultFanCurveSlot(size_t slot_idx);
FanCurveProfileBank GetDefaultFanCurveBank();
std::wstring SanitizeProfileName(const std::wstring& raw, const std::wstring& fallback);

// Shareable JSON serialization & parsing (zero external JSON library).
std::string SerializeFanCurveProfileJson(const FanCurveProfile& profile);
std::string SerializeFanCurveBankJson(const FanCurveProfileBank& bank);
FanCurveImportResult ParseFanCurveImportText(const std::string& utf8_content);

// File I/O helpers (UTF-8, max 64 KB safety limit).
bool ExportFanCurveFile(const std::wstring& path, const std::string& utf8_content, std::wstring& err);
bool ImportFanCurveFile(const std::wstring& path, FanCurveImportResult& out, std::wstring& err);

struct FanCurveSensorReading {
    int temp_c = -1;
    bool has_cpu_temp = false;
    std::wstring source_label;
};

// Picks the hottest valid thermal sensor across CPU (ACPI thermal zone), GPU (NVML), and BIOS sensors.
FanCurveSensorReading ResolveFanCurveSensor(
    int cpu_temp_c,
    int gpu_temp_c,
    int bios_ir_temp_c,
    int bios_pch_temp_c = -1,
    int bios_vrm_temp_c = -1);

// Stateful EWMA temperature smoother + hysteresis & ramp-down damper so fans
// ignore brief 1-second CPU boost spikes (e.g. Ryzen HX) while responding fast
// to real sustained load and instantly to emergency temps (>= 92 C).
class FanCurveController {
public:
    void Reset();

    // Evaluates target fan % from a single temperature with hysteresis & ramp-down damping.
    uint8_t Update(const FanCurvePoints& pts, int temp_c);

    // Evaluates target fan % from multi-sensor live readings using HP-style asymmetric
    // EWMA on CPU temp (slow up / fast down), fast GPU tracking, an independent chassis
    // IR skin ramp (42..52 C), and instantaneous raw emergency override (>= 92 C CPU/GPU
    // or >= 52 C chassis IR).
    uint8_t UpdateSensors(
        const FanCurvePoints& pts,
        int raw_cpu_c,
        int raw_gpu_c,
        int raw_chassis_c);

    bool HasOutput() const { return initialized_; }
    uint8_t LastPct() const { return last_pct_; }
    int SmoothedTempC() const { return smoothed_temp_c_; }

private:
    bool initialized_ = false;
    uint8_t last_pct_ = 0;
    int last_trigger_temp_c_ = 0;
    bool has_ewma_cpu_ = false;
    double ewma_cpu_c_ = 0.0;
    int invalid_cpu_ticks_ = 0;
    bool has_ewma_other_ = false;
    double ewma_other_c_ = 0.0;
    int smoothed_temp_c_ = 0;
};

// Independent 3-sensor dual-threshold step fan engine modeled directly on HP's
// SwFanControl.FanControlTuning (separate CPU EWMA, GPU raw, and Chassis IR raw curves
// with High/Low trigger hysteresis, 0 RPM idle mode, and BIOS FanTable RPM scaling).
struct ProfileAutoFanTable {
    double lambda_inc = 0.07;
    double lambda_dec = 0.50;
    bool allow_zero_rpm_idle = false;
    std::vector<int> cpu_high_c;
    std::vector<int> cpu_low_c;
    std::vector<uint8_t> cpu_speed_pct;  // % of FanTable::MaxFan0Level (0 = idle stop)
    std::vector<int> gpu_high_c;
    std::vector<int> gpu_low_c;
    std::vector<uint8_t> gpu_speed_pct;
    std::vector<int> ir_high_c;
    std::vector<int> ir_low_c;
    std::vector<uint8_t> ir_speed_pct;
};

struct SwFanDecision {
    uint8_t target_pct = 0;              // 0..100 (% of MaxFan0Level)
    uint8_t target_cpu_level = 0;        // 100-RPM units (0 = idle stop)
    int ewma_cpu_c = 0;
    bool idle_mode = false;
    const wchar_t* driver_sensor = L"CPU";  // Dominant sensor: CPU / GPU / IR / Idle / Safety
};

ProfileAutoFanTable GetProfileAutoFanTable(ThermalProfile profile);

// Exact port of HP SwFanControl.FanTuning(ref step, temp, high, low, speeds).
uint8_t StepDualThresholdFan(
    int& step,
    double temp_c,
    const std::vector<int>& high_triggers,
    const std::vector<int>& low_triggers,
    const std::vector<uint8_t>& speeds);

class SwFanController {
public:
    void Reset();

    SwFanDecision Update(
        ThermalProfile profile,
        const FanTable& table,
        int raw_cpu_c,
        int raw_gpu_c,
        int raw_ir_c,
        bool force_step = false);

    bool IsIdleMode() const { return last_idle_; }
    double EwmaCpuC() const { return ewma_cpu_c_; }

private:
    bool has_ewma_cpu_ = false;
    double ewma_cpu_c_ = 0.0;
    int invalid_cpu_ticks_ = 0;
    int cpu_step_ = -1;
    int gpu_step_ = -1;
    int ir_step_ = -1;
    bool last_idle_ = false;
    uint8_t last_pct_ = 0;
    const wchar_t* last_driver_ = L"CPU";
    int tick_counter_ = 0;
};

}  // namespace badomen
