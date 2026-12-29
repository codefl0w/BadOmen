#include "../src/automation.h"
#include "../src/fan_curve.h"
#include "../src/monitor_ddc.h"
#include "../src/omen_hw.h"
#include "../src/rgb_anim.h"
#include "../src/telemetry.h"
#include "../src/version.h"
#include "../src/wmi_bios.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <iostream>
#include <vector>

using namespace badomen;

int main() {
    // 1. Payload size bucket rounding (matches HP OmenHsaClient rounding)
    assert(HpWmiBios::RoundPayloadSize(0) == 0);
    assert(HpWmiBios::RoundPayloadSize(1) == 4);
    assert(HpWmiBios::RoundPayloadSize(4) == 4);
    assert(HpWmiBios::RoundPayloadSize(5) == 128);
    assert(HpWmiBios::RoundPayloadSize(128) == 128);
    assert(HpWmiBios::RoundPayloadSize(129) == 1024);
    assert(HpWmiBios::RoundPayloadSize(1024) == 1024);
    assert(HpWmiBios::RoundPayloadSize(1025) == 4096);

    assert(std::wstring(HpWmiBios::MethodNameForOutSize(0)) == L"hpqBIOSInt0");
    assert(std::wstring(HpWmiBios::MethodNameForOutSize(4)) == L"hpqBIOSInt4");
    assert(std::wstring(HpWmiBios::MethodNameForOutSize(128)) == L"hpqBIOSInt128");
    assert(std::wstring(HpWmiBios::MethodNameForOutSize(1024)) == L"hpqBIOSInt1024");
    assert(std::wstring(HpWmiBios::MethodNameForOutSize(4096)) == L"hpqBIOSInt4096");

    // 2. SystemDesignData decoding (live capture from 8E35: 230 0 45 1 11 0 1 7 45 ...)
    std::vector<uint8_t> sdd_raw(128, 0);
    sdd_raw[0] = 230; sdd_raw[1] = 0; sdd_raw[2] = 45; sdd_raw[3] = 1;
    sdd_raw[4] = 11;  sdd_raw[5] = 0; sdd_raw[6] = 1;  sdd_raw[7] = 7;
    sdd_raw[8] = 45;

    SystemDesignData sdd = DecodeSystemDesignData(sdd_raw, L"8E35");
    assert(sdd.valid);
    assert(sdd.shipping_adapter_watts == 230);
    assert(sdd.thermal_policy_version == ThermalPolicyVersion::V1);
    assert(sdd.sw_fan_control_supported);
    assert(sdd.extreme_mode_supported);
    assert(!sdd.extreme_mode_unlocked);
    assert(sdd.gpu_support_mask == 7);

    // Forced-V0 legacy 2020 board override (even if byte[3] == 1)
    SystemDesignData sdd_legacy = DecodeSystemDesignData(sdd_raw, L"8746");
    assert(sdd_legacy.thermal_policy_version == ThermalPolicyVersion::V0);

    // 3. Thermal policy V0 vs V1 encoding (including Unleashed / L8 = 0x04)
    assert(EncodeThermalPolicyByte(ThermalProfile::Balanced, ThermalPolicyVersion::V1) == 0x30);
    assert(EncodeThermalPolicyByte(ThermalProfile::Eco, ThermalPolicyVersion::V1) == 0x30);
    assert(EncodeThermalPolicyByte(ThermalProfile::Performance, ThermalPolicyVersion::V1) == 0x31);
    assert(EncodeThermalPolicyByte(ThermalProfile::Cool, ThermalPolicyVersion::V1) == 0x50);
    assert(EncodeThermalPolicyByte(ThermalProfile::Quiet, ThermalPolicyVersion::V1) == 0x50);
    assert(EncodeThermalPolicyByte(ThermalProfile::Unleashed, ThermalPolicyVersion::V1) == 0x04);

    assert(EncodeThermalPolicyByte(ThermalProfile::Balanced, ThermalPolicyVersion::V0) == 0x00);
    assert(EncodeThermalPolicyByte(ThermalProfile::Eco, ThermalPolicyVersion::V0) == 0x00);
    assert(EncodeThermalPolicyByte(ThermalProfile::Performance, ThermalPolicyVersion::V0) == 0x01);
    assert(EncodeThermalPolicyByte(ThermalProfile::Cool, ThermalPolicyVersion::V0) == 0x02);
    assert(EncodeThermalPolicyByte(ThermalProfile::Quiet, ThermalPolicyVersion::V0) == 0x03);
    assert(EncodeThermalPolicyByte(ThermalProfile::Unleashed, ThermalPolicyVersion::V0) == 0x04);

    ThermalProfile parsed_tp = ThermalProfile::Unknown;
    assert(ParseThermalProfile(L"unleashed", parsed_tp) && parsed_tp == ThermalProfile::Unleashed);
    assert(ParseThermalProfile(L"extreme", parsed_tp) && parsed_tp == ThermalProfile::Unleashed);

    // 4. BIOS SwFanControlTable parsing (2-fan laptop & 1-fan Victus)
    std::vector<uint8_t> ft_raw(128, 0);
    ft_raw[0] = 2;  // 2 fans
    ft_raw[1] = 0;
    // Row 0: 2000/1800 RPM @ 33dB; Row 1: 3600/3400 RPM @ 42dB; Row 2: 5500/5500 RPM @ 52dB
    ft_raw[2] = 20; ft_raw[3] = 18; ft_raw[4] = 33;
    ft_raw[5] = 36; ft_raw[6] = 34; ft_raw[7] = 42;
    ft_raw[8] = 55; ft_raw[9] = 55; ft_raw[10] = 52;
    FanTable ft = ParseFanTable(ft_raw);
    assert(ft.valid());
    assert(ft.num_fans == 2);
    assert(ft.rows.size() == 3);
    assert(ft.MinFan0Level() == 20);
    assert(ft.MaxFan0Level() == 55);
    auto lv0 = FanLevelsForPercent(ft, 0);
    auto lv50 = FanLevelsForPercent(ft, 50);
    auto lv100 = FanLevelsForPercent(ft, 100);
    assert(lv0.size() == 2 && lv0[0] == 20 && lv0[1] == 18);
    assert(lv50.size() == 2 && lv50[0] == 36 && lv50[1] == 34);
    assert(lv100.size() == 2 && lv100[0] == 55 && lv100[1] == 55);

    // 5. Fan roles & CleanCreek capability decoding
    std::vector<uint8_t> role_raw(16, 0);
    role_raw[0] = 0x21;  // low nibble=1 (CPU), high nibble=2 (GPU)
    role_raw[8] = 0x03;  // CleanCreek bits set
    bool cc = false;
    auto roles = DecodeFanRoles(role_raw, &cc);
    assert(roles.size() == 2 && roles[0] == FanRole::Cpu && roles[1] == FanRole::Gpu);
    assert(cc);

    // 6. Keyboard lighting type zone counts (4-zone OMEN vs 1-zone Victus vs Per-Key HID)
    assert(ZoneCountForLightingType(KeyboardLightingType::FourZoneWithNumpad) == 4);
    assert(ZoneCountForLightingType(KeyboardLightingType::FourZoneWithoutNumpad) == 4);
    assert(ZoneCountForLightingType(KeyboardLightingType::LegacyFourZone) == 4);
    assert(ZoneCountForLightingType(KeyboardLightingType::OneZoneWithNumpad) == 1);
    assert(ZoneCountForLightingType(KeyboardLightingType::OneZoneWithoutNumpad) == 1);
    assert(ZoneCountForLightingType(KeyboardLightingType::RgbPerKey) == 0);

    // 7. GPU mode encoding/decoding & support mask
    assert(IsGpuModeSupported(sdd.gpu_support_mask, GpuMode::Uma));
    assert(IsGpuModeSupported(sdd.gpu_support_mask, GpuMode::Hybrid));
    assert(IsGpuModeSupported(sdd.gpu_support_mask, GpuMode::Discrete));
    assert(!IsGpuModeSupported(sdd.gpu_support_mask, GpuMode::Optimus));

    GpuMode parsed = GpuMode::Unknown;
    assert(ParseGpuMode(L"hybrid", parsed) && parsed == GpuMode::Hybrid);
    assert(ParseGpuMode(L"DISCRETE", parsed) && parsed == GpuMode::Discrete);
    assert(ParseGpuMode(L"uma", parsed) && parsed == GpuMode::Uma);
    assert(ParseGpuMode(L"optimus", parsed) && parsed == GpuMode::Optimus);
    assert(!ParseGpuMode(L"bogus", parsed));

    assert(EncodeGpuModeByte(GpuMode::Discrete, false) == 0x01);
    assert(EncodeGpuModeByte(GpuMode::Discrete, true) == 0x81);
    bool no_reboot = false;
    assert(DecodeGpuModeByte(0x83, &no_reboot) == GpuMode::Uma && no_reboot);

    // 8. Hex color parsing & 4-zone read-modify-write buffer
    RgbColor c{};
    assert(ParseHexColor(L"#0FD3FA", c) && c.r == 15 && c.g == 211 && c.b == 250);
    assert(ParseHexColor(L"84fa0f", c) && c.r == 132 && c.g == 250 && c.b == 15);
    assert(FormatHexColor({15, 211, 250}) == L"#0FD3FA");

    std::vector<uint8_t> buf(128, 0);
    buf[0] = 3;
    const uint8_t captured[12] = {255, 0, 0, 15, 211, 250, 132, 250, 15, 250, 15, 132};
    for (size_t i = 0; i < 12; ++i) buf[25 + i] = captured[i];

    FourZoneColors decoded{};
    assert(DecodeFourZoneBuffer(buf, decoded));
    assert(decoded.zones[0] == (RgbColor{255, 0, 0}));
    assert(decoded.zones[3] == (RgbColor{250, 15, 132}));
    decoded.zones[3] = {0, 255, 128};
    assert(EncodeFourZoneBuffer(buf, decoded));
    assert(buf[0] == 3);
    assert(buf[34] == 0 && buf[35] == 255 && buf[36] == 128);

    // 9. Backlight & BIOS event descriptions
    assert(EncodeBrightnessByte(true, 100) == 0xE4);
    assert(EncodeBrightnessByte(false, 100) == 0x64);
    BacklightState bl_on = DecodeBrightnessByte(0xE4);
    assert(bl_on.enabled && bl_on.brightness == 100);

    assert(DescribeBiosEvent({bios_event::kEventHotkey, bios_event::kDataOmenKey}) == L"OMEN Key Pressed");
    assert(DescribeBiosEvent({bios_event::kEventPerfHotkeyFnP, bios_event::kDataPerfHotkeyFnP}) == L"Fn+P Performance Hotkey");
    assert(DescribeBiosEvent({bios_event::kEventBacklightFnF4, 1}) == L"Fn+F4 Keyboard Backlight ON");

    WinPowerOverlay ov = WinPowerOverlay::Unknown;
    assert(ParseWinPowerOverlay(L"performance", ov) && ov == WinPowerOverlay::BestPerformance);
    assert(ParseWinPowerOverlay(L"efficiency", ov) && ov == WinPowerOverlay::BestEfficiency);

    // 10. RGB Animation Engine tests
    RgbEffect eff = RgbEffect::Static;
    assert(ParseRgbEffect(L"wave", eff) && eff == RgbEffect::RainbowWave);
    assert(ParseRgbEffect(L"breathe", eff) && eff == RgbEffect::Breathing);
    assert(ParseRgbEffect(L"scanner", eff) && eff == RgbEffect::Scanner);
    assert(ParseRgbEffect(L"thermal", eff) && eff == RgbEffect::ThermalVitals);
    assert(!ParseRgbEffect(L"bogus_effect", eff));

    assert(HsvToRgb(0.0, 1.0, 1.0) == (RgbColor{255, 0, 0}));
    assert(HsvToRgb(120.0, 1.0, 1.0) == (RgbColor{0, 255, 0}));
    assert(HsvToRgb(240.0, 1.0, 1.0) == (RgbColor{0, 0, 255}));

    // Thermal gradient sanity: cool temp should be bluish, hot temp should be reddish
    RgbColor t_cool = TemperatureToColor(38);
    RgbColor t_hot = TemperatureToColor(90);
    assert(t_cool.b > t_cool.r);
    assert(t_hot.r > t_hot.b);

    // RainbowWave should produce distinct colors across physical zones and advance over time
    RgbAnimConfig acfg{};
    acfg.effect = RgbEffect::RainbowWave;
    acfg.speed = 50;
    FourZoneColors f0 = EvaluateRgbAnimation(acfg, 0.0);
    FourZoneColors f1 = EvaluateRgbAnimation(acfg, 1.0);
    assert(!FourZoneColorsEqual(f0, f1));
    assert(f0.zones[0] != f0.zones[2]);  // Right vs Left have distinct wave phase

    // Breathing at t=0 (cos=1 -> trough) must be dimmer than mid-cycle (cos=-1 -> peak)
    acfg.effect = RgbEffect::Breathing;
    acfg.base_colors.zones.fill({200, 0, 0});
    FourZoneColors b_low = EvaluateRgbAnimation(acfg, 0.0);
    FourZoneColors b_hi = EvaluateRgbAnimation(acfg, 3.14159265 / 1.8);
    assert(b_hi.zones[0].r > b_low.zones[0].r);

    // Scanner peak at t=0 sits on Left (zone 2, x=0.05), so zone 2 must be brighter than Right (zone 0)
    acfg.effect = RgbEffect::Scanner;
    acfg.base_colors.zones[3] = {255, 0, 0};
    FourZoneColors sc0 = EvaluateRgbAnimation(acfg, 0.0);
    assert(sc0.zones[2].r > sc0.zones[0].r);

    // 11. Custom Fan Curve Engine tests
    FanCurvePoints bal = GetFanCurvePreset(FanCurvePreset::Balanced);
    assert(DetectFanCurvePreset(bal) == FanCurvePreset::Balanced);
    assert(DetectFanCurvePreset(GetFanCurvePreset(FanCurvePreset::Quiet)) == FanCurvePreset::Quiet);
    assert(DetectFanCurvePreset(GetFanCurvePreset(FanCurvePreset::Aggressive)) == FanCurvePreset::Aggressive);

    // Linear interpolation & endpoint clamping on Balanced (40:20, 55:35, 68:55, 78:80, 88:100)
    assert(EvaluateFanCurveRaw(bal, 30) == 20);
    assert(EvaluateFanCurveRaw(bal, 40) == 20);
    assert(EvaluateFanCurveRaw(bal, 47) == 27);  // 20 + 7/15*15 = 27
    assert(EvaluateFanCurveRaw(bal, 78) == 80);
    assert(EvaluateFanCurveRaw(bal, 88) == 100);

    // Hard thermal safety floors even on an all-zero curve
    FanCurvePoints zero_curve{{{40, 0}, {50, 0}, {60, 0}, {70, 0}, {80, 0}}};
    assert(EvaluateFanCurveRaw(zero_curve, 75) == 0);
    assert(EvaluateFanCurveRaw(zero_curve, 86) == kFanCurveHighSafetyMinPct);
    assert(EvaluateFanCurveRaw(zero_curve, 92) == 100);

    // Point movement enforces neighbor temp gap & monotonic fan %
    FanCurvePoints edited = bal;
    MoveFanCurvePoint(edited, 2, 10, 90);  // tries temp=10 (< pt1+4), pct=90 (> pt3=80)
    assert(edited[2].temp_c == edited[1].temp_c + kFanCurveMinTempGapC);
    assert(edited[2].fan_pct == 90);
    assert(edited[3].fan_pct == 90);  // pushed monotonically
    assert(DetectFanCurvePreset(edited) == FanCurvePreset::Custom);

    // Serialize/parse round-trip
    std::wstring curve_s = FormatFanCurve(edited);
    FanCurvePoints reparsed{};
    assert(ParseFanCurve(curve_s, reparsed));
    assert(reparsed == edited);
    assert(!ParseFanCurve(L"bad:format", reparsed));

    // Hysteresis & damped ramp-down controller
    FanCurveController fc_ctrl;
    assert(fc_ctrl.Update(bal, 78) == 80);
    assert(fc_ctrl.Update(bal, 77) == 80);  // 1 C drop stays inside 2 C deadband
    uint8_t step1 = fc_ctrl.Update(bal, 60);  // big cool-down damped by <= 8% per tick
    assert(step1 == 72);
    assert(fc_ctrl.Update(bal, 92) == 100);  // immediate emergency jump

    // 12. Smart Automation Engine tests (Auto-Hz, Auto-Eco on Battery, Game Auto-Boost)
    std::wstring csv = L"cs2.exe, EldenRing.exe";
    assert(AddExeToWatchList(csv, L"C:\\Games\\Cyberpunk2077.exe"));
    assert(!AddExeToWatchList(csv, L"CS2.EXE"));  // case-insensitive dedup
    auto parsed_exes = ParseExeWatchList(csv);
    assert(parsed_exes.size() == 3 && parsed_exes[0] == L"cs2.exe" && parsed_exes[2] == L"cyberpunk2077.exe");

    std::vector<uint32_t> hz_modes = {48, 60, 120, 240};
    assert(ResolveBatteryRefreshHz(hz_modes, 0) == 60);  // lowest >= 60 Hz
    assert(ResolveBatteryRefreshHz(hz_modes, 48) == 48);
    assert(ResolveAcRefreshHz(hz_modes, 0, 120) == 120);
    assert(ResolveAcRefreshHz(hz_modes, 0, 0) == 240);

    AutomationConfig autocfg{};
    autocfg.auto_hz_on_battery = true;
    autocfg.auto_eco_on_battery = true;
    autocfg.game_boost_enabled = true;
    autocfg.game_boost_profile = ThermalProfile::Unleashed;

    AutomationEngine auto_eng;
    AutomationInputs a_in{};
    a_in.on_ac_power = true;
    a_in.current_hz = 240;
    a_in.supported_hz = hz_modes;
    a_in.current_profile = ThermalProfile::Balanced;
    a_in.bios_ready = true;

    // Initial tick on AC: no spurious changes
    auto a0 = auto_eng.Evaluate(autocfg, a_in);
    assert(!a0.change_hz && !a0.change_profile);

    // Game launches on AC -> boosts Balanced -> Unleashed
    a_in.running_game_exe = L"cs2.exe";
    auto a1 = auto_eng.Evaluate(autocfg, a_in);
    assert(a1.change_profile && a1.target_profile == ThermalProfile::Unleashed);
    assert(auto_eng.IsGameBoostActive());
    a_in.current_profile = ThermalProfile::Unleashed;

    // Unplug AC while game running -> cancels boost, switches to Eco + 60 Hz
    a_in.on_ac_power = false;
    auto a2 = auto_eng.Evaluate(autocfg, a_in);
    assert(a2.change_hz && a2.target_hz == 60);
    assert(a2.change_profile && a2.target_profile == ThermalProfile::Eco);
    assert(auto_eng.IsBatteryEcoActive() && !auto_eng.IsGameBoostActive());
    a_in.current_hz = 60;
    a_in.current_profile = ThermalProfile::Eco;

    // Plug back into AC while game still running -> restores 240 Hz + resumes Unleashed boost
    a_in.on_ac_power = true;
    auto a3 = auto_eng.Evaluate(autocfg, a_in);
    assert(a3.change_hz && a3.target_hz == 240);
    assert(a3.change_profile && a3.target_profile == ThermalProfile::Unleashed);
    assert(auto_eng.IsGameBoostActive());
    a_in.current_hz = 240;
    a_in.current_profile = ThermalProfile::Unleashed;

    // Game exits on AC -> restores pre-boost Balanced profile
    a_in.running_game_exe.clear();
    auto a4 = auto_eng.Evaluate(autocfg, a_in);
    assert(a4.change_profile && a4.target_profile == ThermalProfile::Balanced);
    assert(!auto_eng.IsGameBoostActive());

    // 13. BIOS Unleashed Power Limit encoders (0x20008 / 0x29 & 0x37)
    sdd_raw[4] = 0x1B;  // bit0=SWFan, bit1=Extreme, bit4=TwoBytePL4
    SystemDesignData sdd_2b = DecodeSystemDesignData(sdd_raw, L"8E35");
    assert(sdd_2b.two_byte_power_limit_supported);

    auto p1b = EncodePowerLimits1Byte(65, 95);
    assert(p1b.size() == 4 && p1b[0] == 95 && p1b[1] == 65 && p1b[2] == 0xFF && p1b[3] == 0xFF);
    auto pl4_1b = EncodePl41Byte(180);
    assert(pl4_1b.size() == 4 && pl4_1b[0] == 0xFF && pl4_1b[1] == 0xFF && pl4_1b[2] == 180 && pl4_1b[3] == 0xFF);

    auto p2b = EncodePowerLimits2Byte(110, 260);
    assert(p2b.size() == 128 && p2b[0] == 0x20 && p2b[2] == 0xFF && p2b[3] == 0xFF);
    assert(p2b[6] == (260 & 0xFF) && p2b[7] == (260 >> 8));
    assert(p2b[10] == 110 && p2b[11] == 0);

    auto pl4_2b = EncodePl42Byte(280);
    assert(pl4_2b.size() == 128 && pl4_2b[0] == 0x20);
    assert(pl4_2b[2] == (280 & 0xFF) && pl4_2b[3] == (280 >> 8));
    assert(pl4_2b[6] == 0xFF && pl4_2b[10] == 0xFF);

    auto icc_p = EncodeIccMaxPayload(180);
    assert(icc_p.size() == 128 && icc_p[0] == 0x00 && icc_p[1] == 0x0F && icc_p[2] == 180 && icc_p[3] == 0);

    BiosPowerLimits pl_lim{180, 120, 100, 300};
    SanitizeBiosPowerLimits(pl_lim, 230, true);
    assert(pl_lim.pl1_watts == 180 && pl_lim.pl2_watts == 180 && pl_lim.pl4_watts == 180 && pl_lim.icc_max_amps == 240);

    // 14. CleanCreek Reverse-Fan encoding & safety gating
    uint16_t cc_mask = 0;
    bool cc_flag = false;
    DecodeFanRoles(role_raw, &cc_flag, &cc_mask);
    assert(cc_flag && cc_mask == 0x03);
    auto cc_start = EncodeCleanCreekStartLevels(2, 0x01, 30);  // fan 0 reverse, fan 1 untouched
    assert(cc_start.size() == 2 && cc_start[0] == (0x80u | 30u) && cc_start[1] == 0xFFu);
    auto cc_stop = EncodeCleanCreekStopLevels(2, 0x01);
    assert(cc_stop.size() == 2 && cc_stop[0] == 0x7Fu && cc_stop[1] == 0xFFu);

    std::wstring cc_reason;
    assert(CheckCleanCreekSafety(true, 55, 50, 40, cc_reason));
    assert(!CheckCleanCreekSafety(false, 50, 45, 38, cc_reason));  // battery rejected
    assert(!CheckCleanCreekSafety(true, 78, 50, 40, cc_reason));   // warm CPU rejected
    assert(!CheckCleanCreekSafety(true, 50, 68, 40, cc_reason));   // warm GPU rejected
    assert(!CheckCleanCreekSafety(true, 50, 45, 56, cc_reason));   // warm IR rejected

    // 14b. ACPI Kelvin conversion & multi-sensor FanCurve selection (CPU + GPU + BIOS)
    assert(ConvertAcpiKelvinToCelsius(3450.0) == 72);   // 345.0 K = 71.85 C -> 72 C
    assert(ConvertAcpiKelvinToCelsius(330.0) == 57);    // 330 K = 56.85 C -> 57 C
    assert(ConvertAcpiKelvinToCelsius(0.0) == -1);      // invalid
    assert(ConvertAcpiKelvinToCelsius(5000.0) == -1);   // out of sane range (>115 C)

    auto sr_cpu = ResolveFanCurveSensor(88, 48, 42);
    assert(sr_cpu.temp_c == 88 && sr_cpu.has_cpu_temp && sr_cpu.source_label.find(L"CPU") != std::wstring::npos);
    auto sr_gpu = ResolveFanCurveSensor(62, 74, 44);
    assert(sr_gpu.temp_c == 74 && sr_gpu.has_cpu_temp && sr_gpu.source_label.find(L"GPU") != std::wstring::npos);
    auto sr_nocpu = ResolveFanCurveSensor(-1, 52, 46);
    assert(sr_nocpu.temp_c == 52 && !sr_nocpu.has_cpu_temp);

    // 15. External Monitor DDC/CI parser helpers
    uint8_t vcp_in = 0;
    assert(ParseMonitorInput(L"dp1", vcp_in) && vcp_in == 0x0F);
    assert(ParseMonitorInput(L"HDMI2", vcp_in) && vcp_in == 0x12);
    assert(ParseMonitorInput(L"usb-c", vcp_in) && vcp_in == 0x1B);
    assert(!ParseMonitorInput(L"bogus", vcp_in));
    assert(std::wstring(MonitorInputName(0x0F)) == L"DisplayPort 1");

    uint8_t vcp_pr = 0;
    assert(ParseMonitorColorPreset(L"sRGB", vcp_pr) && vcp_pr == 0x01);
    assert(ParseMonitorColorPreset(L"warm", vcp_pr) && vcp_pr == 0x05);
    assert(ParseMonitorColorPreset(L"cool", vcp_pr) && vcp_pr == 0x08);
    assert(!ParseMonitorColorPreset(L"invalid", vcp_pr));

    // 16. Build ID date formatting ("1108" + YYMMDD)
    assert(BuildIdFromDate("Dec 29 2026") == L"1108261229");
    assert(BuildIdFromDate("Jan  5 2027") == L"1108270105");
    assert(GetAppBuildId().size() == 10 && GetAppBuildId().rfind(L"1108", 0) == 0);

    std::cout << "All BadOmen protocol, animation, fan curve, automation, power limit, CleanCreek & DDC/CI tests passed.\n";
    return 0;
}
