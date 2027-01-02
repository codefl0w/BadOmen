// As will this code, my love for you will outlive me
// Until then, I'll be right where you need me to be
// Whenever and whenever
// If ever
// Ever again
// Live again
// Love again

#include "rgb_anim.h"

#include <algorithm>
#include <cmath>
#include <cwctype>

namespace badomen {

namespace {

// Physical horizontal center of each WMI zone index (0..3) across an OMEN/Victus keyboard:
//   zone 0 = Right / Numpad (x = 0.95)
//   zone 1 = Center         (x = 0.60)
//   zone 2 = Left           (x = 0.05)
//   zone 3 = WASD           (x = 0.25)
constexpr double kZonePhysicalX[4] = {0.95, 0.60, 0.05, 0.25};

std::wstring NormalizeEffectKey(const std::wstring& input) {
    std::wstring s;
    s.reserve(input.size());
    for (wchar_t c : input) {
        if (std::iswspace(c) || c == L'_' || c == L'-') continue;
        s.push_back(static_cast<wchar_t>(std::towlower(c)));
    }
    return s;
}

double Clamp01(double x) {
    return std::clamp(x, 0.0, 1.0);
}

uint8_t ToByte(double v) {
    return static_cast<uint8_t>(std::lround(Clamp01(v) * 255.0));
}

// Perceptual gamma shaping so dim LED PWM levels fade smoothly to the eye.
double PerceptualCurve(double linear) {
    double c = Clamp01(linear);
    return c * c;
}

RgbColor SamplePalette(const RgbColor* stops, size_t count, double phase01) {
    if (count == 0) return {0, 0, 0};
    if (count == 1) return stops[0];
    double p = phase01 - std::floor(phase01);
    double scaled = p * static_cast<double>(count);
    size_t idx0 = static_cast<size_t>(scaled) % count;
    size_t idx1 = (idx0 + 1) % count;
    double frac = scaled - std::floor(scaled);
    return LerpRgb(stops[idx0], stops[idx1], frac);
}

bool IsNearBlack(const RgbColor& c) {
    return (static_cast<int>(c.r) + static_cast<int>(c.g) + static_cast<int>(c.b)) < 24;
}

}  // namespace

const wchar_t* RgbEffectName(RgbEffect effect) {
    switch (effect) {
        case RgbEffect::Static:        return L"Static";
        case RgbEffect::RainbowWave:   return L"Rainbow Wave";
        case RgbEffect::Breathing:     return L"Breathing";
        case RgbEffect::ColorCycle:    return L"Color Cycle";
        case RgbEffect::Scanner:       return L"Scanner";
        case RgbEffect::Fire:          return L"Fire";
        case RgbEffect::CyberWave:     return L"Cyber Wave";
        case RgbEffect::Starlight:     return L"Starlight";
        case RgbEffect::ThermalVitals: return L"Thermal Vitals";
        default:                       return L"Static";
    }
}

bool ParseRgbEffect(const std::wstring& text, RgbEffect& out) {
    std::wstring s = NormalizeEffectKey(text);
    if (s == L"static" || s == L"off" || s == L"none") { out = RgbEffect::Static; return true; }
    if (s == L"wave" || s == L"rainbow" || s == L"rainbowwave") { out = RgbEffect::RainbowWave; return true; }
    if (s == L"breathe" || s == L"breathing" || s == L"pulse") { out = RgbEffect::Breathing; return true; }
    if (s == L"cycle" || s == L"colorcycle" || s == L"spectrum") { out = RgbEffect::ColorCycle; return true; }
    if (s == L"scanner" || s == L"larson" || s == L"knight" || s == L"kitt") { out = RgbEffect::Scanner; return true; }
    if (s == L"fire" || s == L"flame" || s == L"ember") { out = RgbEffect::Fire; return true; }
    if (s == L"cyber" || s == L"cyberwave" || s == L"vapor" || s == L"neon") { out = RgbEffect::CyberWave; return true; }
    if (s == L"starlight" || s == L"sparkle" || s == L"twinkle" || s == L"stars") { out = RgbEffect::Starlight; return true; }
    if (s == L"thermal" || s == L"thermalvitals" || s == L"vitals" || s == L"temp" || s == L"temperature") {
        out = RgbEffect::ThermalVitals;
        return true;
    }
    return false;
}

RgbColor HsvToRgb(double hue_deg, double sat, double val) {
    double h = std::fmod(hue_deg, 360.0);
    if (h < 0.0) h += 360.0;
    double s = Clamp01(sat);
    double v = Clamp01(val);

    double c = v * s;
    double x = c * (1.0 - std::fabs(std::fmod(h / 60.0, 2.0) - 1.0));
    double m = v - c;

    double r = 0, g = 0, b = 0;
    if (h < 60.0)       { r = c; g = x; b = 0; }
    else if (h < 120.0) { r = x; g = c; b = 0; }
    else if (h < 180.0) { r = 0; g = c; b = x; }
    else if (h < 240.0) { r = 0; g = x; b = c; }
    else if (h < 300.0) { r = x; g = 0; b = c; }
    else                { r = c; g = 0; b = x; }

    return {ToByte(r + m), ToByte(g + m), ToByte(b + m)};
}

RgbColor LerpRgb(const RgbColor& a, const RgbColor& b, double t) {
    double k = Clamp01(t);
    auto mix = [&](uint8_t u, uint8_t v) -> uint8_t {
        return static_cast<uint8_t>(std::lround(u + (static_cast<double>(v) - u) * k));
    };
    return {mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b)};
}

RgbColor ScaleRgb(const RgbColor& c, double factor) {
    double f = Clamp01(factor);
    return {
        static_cast<uint8_t>(std::lround(c.r * f)),
        static_cast<uint8_t>(std::lround(c.g * f)),
        static_cast<uint8_t>(std::lround(c.b * f)),
    };
}

RgbColor TemperatureToColor(int temp_c) {
    // 40C=Deep Blue -> 55C=Cyan -> 65C=Green -> 75C=Amber -> 85C+=OMEN Red
    constexpr RgbColor kBlue  = {0, 102, 255};
    constexpr RgbColor kCyan  = {0, 229, 255};
    constexpr RgbColor kGreen = {0, 230, 118};
    constexpr RgbColor kAmber = {255, 171, 0};
    constexpr RgbColor kRed   = {255, 23, 68};

    if (temp_c <= 40) return kBlue;
    if (temp_c < 55)  return LerpRgb(kBlue,  kCyan,  (temp_c - 40.0) / 15.0);
    if (temp_c < 65)  return LerpRgb(kCyan,  kGreen, (temp_c - 55.0) / 10.0);
    if (temp_c < 75)  return LerpRgb(kGreen, kAmber, (temp_c - 65.0) / 10.0);
    if (temp_c < 85)  return LerpRgb(kAmber, kRed,   (temp_c - 75.0) / 10.0);
    return kRed;
}

double RgbSpeedRate(uint8_t speed) {
    // Speed multiplier: speed=50 -> 1.0x, speed=1 -> 0.216x, speed=100 -> 2.5x.
    double spd_clamped = std::clamp(static_cast<double>(speed), 1.0, 100.0);
    return 0.2 + (spd_clamped / 50.0) * 0.8 +
           (spd_clamped > 50.0 ? ((spd_clamped - 50.0) / 50.0) * 0.7 : 0.0);
}

FourZoneColors EvaluateRgbAnimation(const RgbAnimConfig& cfg, double t_sec) {
    double safe_t = std::isfinite(t_sec) ? t_sec : 0.0;
    return EvaluateRgbAnimationAtPhase(cfg, safe_t * RgbSpeedRate(cfg.speed));
}

FourZoneColors EvaluateRgbAnimationAtPhase(const RgbAnimConfig& cfg, double phase_sec) {
    FourZoneColors out = cfg.base_colors;

    double t = std::isfinite(phase_sec) ? phase_sec : 0.0;
    double dir = cfg.reverse ? -1.0 : 1.0;

    switch (cfg.effect) {
        case RgbEffect::Static:
            return cfg.base_colors;

        case RgbEffect::RainbowWave: {
            for (size_t z = 0; z < 4; ++z) {
                double x = kZonePhysicalX[z];
                double hue = (x * 220.0 * dir) - (t * 95.0);
                out.zones[z] = HsvToRgb(hue, 1.0, 1.0);
            }
            return out;
        }

        case RgbEffect::Breathing: {
            // Smooth sine breath between 8% and 100% perceptual brightness.
            double wave = 0.5 - 0.5 * std::cos(t * 1.8);
            double level = 0.08 + 0.92 * PerceptualCurve(wave);
            for (size_t z = 0; z < 4; ++z) {
                RgbColor base = IsNearBlack(cfg.base_colors.zones[z])
                                    ? RgbColor{230, 16, 32}
                                    : cfg.base_colors.zones[z];
                out.zones[z] = ScaleRgb(base, level);
            }
            return out;
        }

        case RgbEffect::ColorCycle: {
            double hue = t * 48.0 * (cfg.reverse ? -1.0 : 1.0);
            RgbColor c = HsvToRgb(hue, 1.0, 1.0);
            out.zones.fill(c);
            return out;
        }

        case RgbEffect::Scanner: {
            // Larson scanner sweeping smoothly across [0.0, 1.0] and back.
            double pos = 0.5 - 0.5 * std::cos(t * 2.4);
            if (cfg.reverse) pos = 1.0 - pos;
            RgbColor beam{255, 12, 28};
            if (!IsNearBlack(cfg.base_colors.zones[3])) {
                beam = cfg.base_colors.zones[3];
            } else if (!IsNearBlack(cfg.base_colors.zones[0])) {
                beam = cfg.base_colors.zones[0];
            }
            for (size_t z = 0; z < 4; ++z) {
                double dist = kZonePhysicalX[z] - pos;
                double glow = std::exp(-(dist * dist) / (2.0 * 0.16 * 0.16));
                double level = 0.04 + 0.96 * glow;
                out.zones[z] = ScaleRgb(beam, level);
            }
            return out;
        }

        case RgbEffect::Fire: {
            constexpr RgbColor kFireStops[4] = {
                {140, 8, 0},
                {255, 42, 0},
                {255, 118, 0},
                {255, 188, 28},
            };
            constexpr double kSeeds[4] = {0.0, 1.7, 3.1, 4.9};
            for (size_t z = 0; z < 4; ++z) {
                double p = kSeeds[z];
                // Layered incommensurate sines produce natural organic flame flicker.
                double flicker = 0.50 +
                                 0.24 * std::sin(t * 3.7 + p * 2.1) +
                                 0.16 * std::sin(t * 7.3 + p * 4.3) +
                                 0.10 * std::cos(t * 11.9 + p * 1.3);
                double intensity = Clamp01(flicker);
                // Map intensity along warm fire palette without wrapping back to dark.
                double idx_f = intensity * 3.0;
                size_t i0 = std::min<size_t>(static_cast<size_t>(idx_f), 2);
                double frac = idx_f - static_cast<double>(i0);
                out.zones[z] = LerpRgb(kFireStops[i0], kFireStops[i0 + 1], frac);
            }
            return out;
        }

        case RgbEffect::CyberWave: {
            constexpr RgbColor kCyberStops[4] = {
                {0, 230, 255},    // Electric Cyan
                {115, 30, 255},   // Neon Violet
                {255, 0, 140},    // Hot Magenta
                {255, 200, 0},    // Cyber Gold
            };
            for (size_t z = 0; z < 4; ++z) {
                double x = kZonePhysicalX[z];
                double phase = (x * 0.65 * dir) - (t * 0.24);
                out.zones[z] = SamplePalette(kCyberStops, 4, phase);
            }
            return out;
        }

        case RgbEffect::Starlight: {
            constexpr RgbColor kStarStops[4] = {
                {120, 200, 255},
                {185, 120, 255},
                {255, 150, 225},
                {220, 245, 255},
            };
            constexpr double kFreqs[4] = {1.13, 1.47, 1.79, 2.11};
            constexpr double kOffsets[4] = {0.2, 1.9, 3.6, 5.1};
            for (size_t z = 0; z < 4; ++z) {
                double s = 0.5 + 0.5 * std::sin(t * kFreqs[z] + kOffsets[z]);
                // Sharp twinkle peaks over a soft deep-indigo night sky base.
                double sparkle = std::pow(s, 4.0);
                RgbColor sky = {10, 14, 42};
                RgbColor star = SamplePalette(kStarStops, 4, t * 0.08 + z * 0.25);
                out.zones[z] = LerpRgb(sky, star, sparkle);
            }
            return out;
        }

        case RgbEffect::ThermalVitals: {
            if (cfg.thermal_temp_c <= 0) {
                // Missing telemetry: subtle neutral slate-blue breathing so it never mimics cool 40 C.
                double shimmer = 0.5 + 0.5 * std::sin(t * 1.2);
                out.zones.fill(ScaleRgb({72, 112, 185}, 0.55 + 0.35 * shimmer));
                return out;
            }
            RgbColor col = TemperatureToColor(cfg.thermal_temp_c);
            double shimmer = 0.5 + 0.5 * std::sin(t * 1.4);
            double normal_factor = 0.88 + 0.12 * shimmer;
            double factor = normal_factor;
            if (cfg.thermal_temp_c >= 86) {
                // Smoothly blend into overheat alert pulse across 86..90 C to avoid abrupt jumps at 88 C.
                double blend = Clamp01((static_cast<double>(cfg.thermal_temp_c) - 85.0) / 5.0);
                double pulse = 0.5 + 0.5 * std::sin(t * 4.5);
                double alert_factor = 0.45 + 0.55 * pulse;
                factor = normal_factor + (alert_factor - normal_factor) * blend;
            }
            out.zones.fill(ScaleRgb(col, factor));
            return out;
        }
    }
    return out;
}

bool FourZoneColorsEqual(const FourZoneColors& a, const FourZoneColors& b) {
    for (size_t i = 0; i < 4; ++i) {
        if (a.zones[i] != b.zones[i]) return false;
    }
    return true;
}

}  // namespace badomen
