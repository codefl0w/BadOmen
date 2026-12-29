#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace badomen {

constexpr size_t kFanCurvePointCount = 5;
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

// Stateful hysteresis & ramp-down damper so fans respond fast to heat spikes
// without oscillating on 1-2 C sensor jitter.
class FanCurveController {
public:
    void Reset();

    // Evaluates target fan % with hysteresis deadband and smooth ramp-down damping.
    uint8_t Update(const FanCurvePoints& pts, int temp_c);

    bool HasOutput() const { return initialized_; }
    uint8_t LastPct() const { return last_pct_; }

private:
    bool initialized_ = false;
    uint8_t last_pct_ = 0;
    int last_trigger_temp_c_ = 0;
};

}  // namespace badomen
