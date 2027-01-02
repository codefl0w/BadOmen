#pragma once

#include "omen_hw.h"

#include <cstdint>
#include <string>

namespace badomen {

enum class RgbEffect : uint8_t {
    Static = 0,
    RainbowWave = 1,
    Breathing = 2,
    ColorCycle = 3,
    Scanner = 4,
    Fire = 5,
    CyberWave = 6,
    Starlight = 7,
    ThermalVitals = 8,
};

struct RgbAnimConfig {
    RgbEffect effect = RgbEffect::Static;
    uint8_t speed = 50;           // 1..100 (50 = normal)
    bool reverse = false;         // flips wave/scanner direction
    FourZoneColors base_colors{}; // user palette for Breathing / Scanner accent
    int thermal_temp_c = 50;      // live GPU/BIOS temp for ThermalVitals
};

// Formatting & parsing helpers.
const wchar_t* RgbEffectName(RgbEffect effect);
bool ParseRgbEffect(const std::wstring& text, RgbEffect& out);

// Color math & speed helpers (exposed for unit tests).
RgbColor HsvToRgb(double hue_deg, double sat, double val);
RgbColor LerpRgb(const RgbColor& a, const RgbColor& b, double t);
RgbColor ScaleRgb(const RgbColor& c, double factor);
RgbColor TemperatureToColor(int temp_c);
double RgbSpeedRate(uint8_t speed);

// Renders a single frame for all 4 zones at elapsed time `t_sec`.
// Physical layout is automatically accounted for:
//   Zone 2 = Left (x=0.05), Zone 3 = WASD (x=0.25), Zone 1 = Center (x=0.60), Zone 0 = Right (x=0.95).
FourZoneColors EvaluateRgbAnimation(const RgbAnimConfig& cfg, double t_sec);

// Renders a single frame at a pre-integrated animation phase `phase_sec` (avoids jumps on live speed changes).
FourZoneColors EvaluateRgbAnimationAtPhase(const RgbAnimConfig& cfg, double phase_sec);

// Returns true if two FourZoneColors frames are identical (for WMI delta skipping).
bool FourZoneColorsEqual(const FourZoneColors& a, const FourZoneColors& b);

}  // namespace badomen
