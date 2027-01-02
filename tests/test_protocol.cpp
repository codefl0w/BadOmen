// It will all be okay
// Maybe not soon
// But it will be
// Where there is life, there is hope

#include "../src/automation.h"
#include "../src/config.h"
#include "../src/fan_curve.h"
#include "../src/hub_control.h"
#include "../src/monitor_ddc.h"
#include "../src/nvapi_ctrl.h"
#include "../src/omen_hw.h"
#include "../src/optimizer.h"
#include "../src/power_governor.h"
#include "../src/rgb_anim.h"
#include "../src/telemetry.h"
#include "../src/version.h"
#include "../src/wmi_bios.h"

#include <winioctl.h>

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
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
    sdd_raw[8] = 45;  sdd_raw[9] = 0x35; sdd_raw[10] = 0x1E; sdd_raw[11] = 0x03;

    SystemDesignData sdd = DecodeSystemDesignData(sdd_raw, L"8E35");
    assert(sdd.valid);
    assert(sdd.shipping_adapter_watts == 230);
    assert(sdd.thermal_policy_version == ThermalPolicyVersion::V1);
    assert(sdd.sw_fan_control_supported);
    assert(sdd.extreme_mode_supported);
    assert(!sdd.extreme_mode_unlocked);
    assert(sdd.dt_bios_fan_control);  // 0x0B = 0b1011 has bit 3 set (only gates DT fan control on desktops)
    assert(sdd.bios_defined_oc_supported);
    assert(sdd.gpu_support_mask == 7);
    assert(sdd.default_concurrent_tdp == 45);
    assert(sdd.load_line_levels == 5 && sdd.default_load_line == 3);
    assert(sdd.sensor_mask == 0x1E && sdd.use_board_sensor_as_ir);
    assert(sdd.hotkey_fn_p_flag && sdd.hotkey_fn_f1_flag);

    // Smart Adapter status decoding (0x01 / 0x0F)
    AdapterStatusInfo adp_ok = DecodeAdapterStatus({1, 0x80, 20, 46});  // MeetsRequirement, 230W
    assert(adp_ok.valid && adp_ok.adapter_watts == 230 && !adp_ok.low_wattage && adp_ok.supports_barrel);
    AdapterStatusInfo adp_low = DecodeAdapterStatus({2, 0x80, 20, 20}); // BelowRequirement, 100W
    assert(adp_low.valid && adp_low.adapter_watts == 100 && adp_low.low_wattage);
    AdapterStatusInfo adp_usbc_low = DecodeAdapterStatus({5, 0x80, 20, 13}); // Type-C 65W < 100W design
    assert(adp_usbc_low.valid && adp_usbc_low.low_wattage && adp_usbc_low.usbc_design_watts == 100);
    AdapterStatusInfo adp_usbc_ok = DecodeAdapterStatus({5, 0x80, 20, 20});  // Type-C 100W == 100W design
    assert(adp_usbc_ok.valid && !adp_usbc_ok.low_wattage);

    // Thermal throttling byte[2] == 1 decoding (0x20008 / 0x35)
    assert(!DecodeThermalThrottling({1, 0, 0, 0}));  // byte[0]=1 must NOT trigger throttling!
    assert(DecodeThermalThrottling({0, 0, 1, 0}));   // byte[2]=1 triggers throttling
    assert(!DecodeThermalThrottling({0, 1}));        // too short

    // Forced-V0 legacy 2020 board override (even if byte[3] == 1)
    SystemDesignData sdd_legacy = DecodeSystemDesignData(sdd_raw, L"8746");
    assert(sdd_legacy.thermal_policy_version == ThermalPolicyVersion::V0);

    // 3. Thermal policy V0 vs V1 encoding (matching HP PerformanceControlHelper.SetFanMode)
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

    // 3b. Per-profile GPU power (HP UpdateTgpPpab + GPS=87 / 0x57) & CPU power targets
    GpuPowerState gp_eco = GpuPowerForProfile(ThermalProfile::Eco);
    assert(!gp_eco.ctgp && !gp_eco.ppab && gp_eco.dstate == 1 && gp_eco.gps == 87);
    GpuPowerState gp_bal = GpuPowerForProfile(ThermalProfile::Balanced);
    assert(!gp_bal.ctgp && gp_bal.ppab && gp_bal.dstate == 1 && gp_bal.gps == 87);
    GpuPowerState gp_unl = GpuPowerForProfile(ThermalProfile::Unleashed);
    assert(gp_unl.ctgp && gp_unl.ppab && gp_unl.dstate == 1 && gp_unl.gps == 87);

    ProfilePowerTarget pt_eco = ProfilePowerDefaults(ThermalProfile::Eco, 230, false);
    ProfilePowerTarget pt_bal = ProfilePowerDefaults(ThermalProfile::Balanced, 230, false);
    ProfilePowerTarget pt_perf = ProfilePowerDefaults(ThermalProfile::Performance, 230, false);
    ProfilePowerTarget pt_unl = ProfilePowerDefaults(ThermalProfile::Unleashed, 230, false);
    assert(pt_eco.pl1_watts < pt_bal.pl1_watts);
    assert(pt_bal.pl1_watts < pt_perf.pl1_watts);
    assert(pt_perf.pl1_watts < pt_unl.pl1_watts && pt_unl.pl1_watts == 80 && pt_unl.concurrent_tdp == 72);
    auto tpp_pkt = EncodeConcurrentTdp1Byte(72);
    assert(tpp_pkt.size() == 4 && tpp_pkt[0] == 0xFF && tpp_pkt[1] == 0xFF && tpp_pkt[2] == 0xFF && tpp_pkt[3] == 72);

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
    assert(lv50.size() == 2 && lv50[0] == 38 && lv50[1] == 36);  // continuous 100-RPM + differential GPU offset (-2)
    assert(lv100.size() == 2 && lv100[0] == 55 && lv100[1] == 55);
    auto lv_idle = FanLevelsForCpuRpm(ft, 0);
    assert(lv_idle.size() == 2 && lv_idle[0] == 0 && lv_idle[1] == 0);
    auto lv_diff = FanLevelsForCpuRpm(ft, 40);  // matches row 1 (36/34 -> diff -2) => 40/38
    assert(lv_diff.size() == 2 && lv_diff[0] == 40 && lv_diff[1] == 38);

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

    // EWMA spike rejection + raw emergency override + independent chassis IR ramp + 3-sensor SwFanController
    FanCurvePoints prof_bal = GetProfileAutoFanCurve(ThermalProfile::Balanced);
    FanCurvePoints prof_unl = GetProfileAutoFanCurve(ThermalProfile::Unleashed);
    assert(EvaluateFanCurveRaw(prof_unl, 72) > EvaluateFanCurveRaw(prof_bal, 72) + 30);
    FanCurveController ewma_ctrl;
    uint8_t base_pct = ewma_ctrl.UpdateSensors(bal, 60, 45, 36);
    // Single 1-tick +24 C Ryzen CPU spike to 84 C should NOT slam fans straight to 90%
    uint8_t spike_pct = ewma_ctrl.UpdateSensors(bal, 84, 45, 36);
    assert(spike_pct < 60 && spike_pct >= base_pct);
    // Hot chassis IR (46 C) independently ramps fan floor even when CPU/GPU are cool
    FanCurveController ir_ctrl;
    assert(ir_ctrl.UpdateSensors(bal, 48, 42, 46) >= 65);
    // Raw >= 92 C emergency still hits 100% immediately
    assert(ewma_ctrl.UpdateSensors(bal, 93, 45, 36) == 100);

    // 3-Sensor Dual-Threshold SwFanController (matches HP SwFanControl + Khalilah 8E35 table)
    std::vector<uint8_t> ft48_raw(128, 0);
    ft48_raw[0] = 2; ft48_raw[1] = 0;
    ft48_raw[2] = 19; ft48_raw[3] = 19; ft48_raw[4] = 30;
    ft48_raw[5] = 32; ft48_raw[6] = 32; ft48_raw[7] = 42;
    ft48_raw[8] = 48; ft48_raw[9] = 48; ft48_raw[10] = 54;
    FanTable ft48 = ParseFanTable(ft48_raw);

    SwFanController sw_ctrl;
    // Balanced cool idle drops to true 0 RPM
    SwFanDecision d_idle = sw_ctrl.Update(ThermalProfile::Balanced, ft48, 46, 40, 32, true);
    assert(d_idle.idle_mode && d_idle.target_cpu_level == 0 && d_idle.target_pct == 0);
    // Balanced stays capped at ~3200 RPM (32) even at 92 C
    sw_ctrl.Reset();
    SwFanDecision d_bal_hot = sw_ctrl.Update(ThermalProfile::Balanced, ft48, 92, 65, 38, true);
    assert(!d_bal_hot.idle_mode && d_bal_hot.target_cpu_level == 32);
    // Performance caps around 4100 RPM (41) at 90 C
    sw_ctrl.Reset();
    SwFanDecision d_perf_hot = sw_ctrl.Update(ThermalProfile::Performance, ft48, 90, 78, 38, true);
    assert(d_perf_hot.target_cpu_level == 41);
    // Unleashed ramps straight to 4800 RPM (48) at 86 C GPU or 85 C+ CPU
    sw_ctrl.Reset();
    SwFanDecision d_unl_hot = sw_ctrl.Update(ThermalProfile::Unleashed, ft48, 86, 87, 40, true);
    assert(d_unl_hot.target_cpu_level == 48 && d_unl_hot.target_pct == 100);
    // Independent IR sensor (46 C) drives Balanced up to 2800 RPM (28) even with cool CPU/GPU
    sw_ctrl.Reset();
    SwFanDecision d_ir_hot = sw_ctrl.Update(ThermalProfile::Balanced, ft48, 52, 46, 46, true);
    assert(d_ir_hot.target_cpu_level == 28 && std::wstring(d_ir_hot.driver_sensor) == L"IR");

    // Dual-threshold hysteresis holds step until dropping below Low threshold
    int hstep = -1;
    std::vector<int> hi = {60, 70, 80};
    std::vector<int> lo = { 0, 55, 65};
    std::vector<uint8_t> sp = {20, 40, 60};
    assert(StepDualThresholdFan(hstep, 72.0, hi, lo, sp) == 60 && hstep == 2);
    assert(StepDualThresholdFan(hstep, 68.0, hi, lo, sp) == 60 && hstep == 2);  // above low[2]=65: holds
    assert(StepDualThresholdFan(hstep, 65.0, hi, lo, sp) == 40 && hstep == 1);  // <= low[2]: steps down

    // NVIDIA PCI D0/D3 power state classification (zero-wake Hybrid guard)
    assert(IsNvidiaPciHardwareId(L"PCI\\VEN_10DE&DEV_2D18&SUBSYS_8E35103C"));
    assert(!IsNvidiaPciHardwareId(L"PCI\\VEN_1002&DEV_164E"));
    assert(ClassifyDevicePowerState(0, 0, 1 /* PowerDeviceD0 */) == NvDevicePowerState::ActiveD0);
    assert(ClassifyDevicePowerState(0, 0, 4 /* PowerDeviceD3 */) == NvDevicePowerState::SleepingD3);
    assert(ClassifyDevicePowerState(0x400 /* DN_HAS_PROBLEM */, 22 /* CM_PROB_DISABLED */, 1) == NvDevicePowerState::Disabled);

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

    auto p1b = EncodePowerLimits1Byte(65, 95, false);
    assert(p1b.size() == 4 && p1b[0] == 95 && p1b[1] == 65 && p1b[2] == 0xFF && p1b[3] == 0xFF);
    auto p1b_intel = EncodePowerLimits1Byte(65, 95, true);
    assert(p1b_intel.size() == 4 && p1b_intel[0] == 0xFF && p1b_intel[1] == 65 && p1b_intel[2] == 0xFF && p1b_intel[3] == 0xFF);
    assert(IsIntelCpuName(L"Intel(R) Core(TM) i9-14900HX"));
    assert(!IsIntelCpuName(L"AMD Ryzen 9 8940HX with Radeon Graphics"));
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

    // 16. Closed-Loop Adaptive Power Governor tests (IR surface, GPU share, battery drain, PCH/VRM, low-wattage PSU)
    {
        AdaptivePowerConfig gcfg{};
        gcfg.enabled = true;
        gcfg.unleashed_surface_temp_c = 50;
        gcfg.max_battery_drain_pct = 20;  // 80% floor

        AdaptivePowerGovernor gov;
        GpuPowerState unl_gp = GpuPowerForProfile(ThermalProfile::Unleashed);
        gov.Reset(ThermalProfile::Unleashed, 80, 105, unl_gp);

        AdaptivePowerInputs gin{};
        gin.profile = ThermalProfile::Unleashed;
        gin.on_ac_power = true;
        gin.shipping_adapter_watts = 230;
        gin.default_concurrent_tdp = 45;
        gin.cpu_temp_c = 70;
        gin.gpu_temp_c = 62;
        gin.gpu_util_pct = 20;
        gin.gpu_power_watts = 10.0;
        gin.ir_temp_c = 38;
        gin.battery_pct = 100;

        // Nominal tick -> no redundant writes
        auto g0 = gov.Step(gcfg, gin, true);
        assert(!g0.write_pl1 && !g0.write_gpu_power && g0.clip_reason == PowerClipReason::None && g0.active_pl1_watts == 80);

        // IR hits Unleashed surface limit (50 C) -> PL1 steps down -5W (75W) and PPAB turns off
        gin.ir_temp_c = 50;
        auto g1 = gov.Step(gcfg, gin, true);
        assert(g1.write_pl1 && g1.pl1_watts == 75);
        assert(g1.write_gpu_power && g1.gpu_power.ctgp && !g1.gpu_power.ppab);
        assert(g1.ir_clipped && g1.clip_reason == PowerClipReason::IrSurface);

        // IR cools to release threshold (50 - 7 = 43 C) -> releases IR clip, restores PPAB + TPP
        gin.ir_temp_c = 43;
        auto g2 = gov.Step(gcfg, gin, true);
        assert(!g2.ir_clipped);
        assert(g2.write_gpu_power && g2.gpu_power.ctgp && g2.gpu_power.ppab && g2.reassert_tpp_watts == 72);

        // Hybrid battery drain on AC while gaming below floor (78% < 80%) -> steps PL1 down 1W
        gov.Reset(ThermalProfile::Unleashed, 80, 105, unl_gp);
        gin.ir_temp_c = 38;
        gin.gpu_util_pct = 85;
        gin.battery_pct = 79;
        gov.Step(gcfg, gin, false);  // seed prev_battery_pct_
        gin.battery_pct = 78;        // draining on AC below 80% floor
        auto gb = gov.Step(gcfg, gin, false);
        assert(gb.battery_drain_clipped && gb.write_pl1 && gb.pl1_watts == 79);
        assert(gb.clip_reason == PowerClipReason::BatteryDrain);

        // Dynamic GPU power sharing on 230W PSU with 140W GPU draw -> caps CPU PL1 down to 45W
        gov.Reset(ThermalProfile::Unleashed, 80, 105, unl_gp);
        gin.battery_pct = 100;
        gin.gpu_power_watts = 140.0;
        auto gp_share = gov.Step(gcfg, gin, false);
        assert(gp_share.write_pl1 && gp_share.pl1_watts == 45 && gp_share.clip_reason == PowerClipReason::GpuPowerShare);

        // PCH overheat (> 90 C) caps PL1 to DefaultConcurrentTdp (45W) with hysteresis down to 85 C
        gov.Reset(ThermalProfile::Unleashed, 80, 105, unl_gp);
        gin.gpu_power_watts = 10.0;
        gin.pch_temp_c = 93;
        auto gpch = gov.Step(gcfg, gin, false);
        assert(gpch.pch_overheating && gpch.write_pl1 && gpch.pl1_watts == 45 && gpch.clip_reason == PowerClipReason::PchThermal);
        gin.pch_temp_c = 88;
        assert(gov.Step(gcfg, gin, false).pch_overheating);
        gin.pch_temp_c = 85;
        assert(!gov.Step(gcfg, gin, false).pch_overheating);

        // Intel VRM overheat (> 95 C) drops PL4 to 110W and restores default 160W at <= 88 C
        gov.Reset(ThermalProfile::Performance, 60, 85, unl_gp);
        gin.profile = ThermalProfile::Performance;
        gin.pch_temp_c = 55;
        gin.is_intel = true;
        gin.default_pl4_watts = 160;
        gin.vrm_temp_c = 98;
        auto gvrm1 = gov.Step(gcfg, gin, false);
        assert(gvrm1.vrm_overheating && gvrm1.write_pl4 && gvrm1.pl4_watts == 110);
        gin.vrm_temp_c = 86;
        auto gvrm2 = gov.Step(gcfg, gin, false);
        assert(!gvrm2.vrm_overheating && gvrm2.write_pl4 && gvrm2.pl4_watts == 160);

        // Low-wattage adapter disables cTGP/PPAB and clamps PL1 to lower bound
        gov.Reset(ThermalProfile::Unleashed, 80, 105, unl_gp);
        gin.profile = ThermalProfile::Unleashed;
        gin.is_intel = false;
        gin.vrm_temp_c = 50;
        gin.low_wattage_adapter = true;
        auto glow = gov.Step(gcfg, gin, false);
        assert(glow.write_pl1 && glow.pl1_watts == 45);
        assert(glow.write_gpu_power && !glow.gpu_power.ctgp && !glow.gpu_power.ppab);
        assert(glow.clip_reason == PowerClipReason::LowWattageAdapter);

        // Battery DC or Eco mode emits zero writes
        gin.low_wattage_adapter = false;
        gin.on_ac_power = false;
        auto gdc = gov.Step(gcfg, gin, true);
        assert(!gdc.write_pl1 && !gdc.write_gpu_power && !gdc.write_pl4);
    }

    // 17. Batch 3: BIOS CPU Load-Line (0x36/0x37), Memory XMP (0x18), Desktop Fan (0x32), NVAPI DRS & Pstates20
    {
        auto ll_pay = EncodeLoadLinePayload(4);
        assert(ll_pay.size() == 128 && ll_pay[0] == 0x00 && ll_pay[1] == 0x0D && ll_pay[2] == 4);
        assert(DecodeLoadLineResponse({0x00, 0x0D, 3, 0x00}) == 3);
        assert(DecodeLoadLineResponse({0x00}) == 0);

        // XMP speed pairs are big-endian hex MHz: 0x15E0 = 5600 MHz, 0x1770 = 6000 MHz
        std::vector<uint8_t> xmp_buf(128, 0);
        xmp_buf[0] = 1;     // mode_index
        xmp_buf[2] = 1;     // HP certified
        xmp_buf[3] = 0x15;
        xmp_buf[4] = 0xE0;  // 5600 MHz
        xmp_buf[5] = 0x17;
        xmp_buf[6] = 0x70;  // 6000 MHz
        auto xmp = DecodeMemoryXmpInfo(xmp_buf);
        assert(xmp.valid && xmp.mode_index == 1 && xmp.hp_certified);
        assert(xmp.speeds_mhz.size() == 2 && xmp.speeds_mhz[0] == 5600 && xmp.speeds_mhz[1] == 6000);
        auto xmp_empty = DecodeMemoryXmpInfo(std::vector<uint8_t>(128, 0));
        assert(!xmp_empty.valid && !xmp_empty.hp_certified && xmp_empty.speeds_mhz.empty());

        // Desktop 7-slot fan duty encoder (0x20008 / 0x32): clamps 0..100, preserves 0xFF skip, pads slots < 7 with 0xFF
        auto dt = EncodeDesktopFanLevels({65, 0xFF, 120, 40});
        assert(dt.size() == 128);
        assert(dt[0] == 65 && dt[1] == 0xFF && dt[2] == 100 && dt[3] == 40);
        assert(dt[4] == 0xFF && dt[5] == 0xFF && dt[6] == 0xFF && dt[7] == 0x00);

        // NVAPI DRS & Pstates20 pure helpers
        assert(IsValidMaxFrameRate(0) && IsValidMaxFrameRate(60) && IsValidMaxFrameRate(1000));
        assert(!IsValidMaxFrameRate(10) && !IsValidMaxFrameRate(1001));
        assert(ComputeEcoTargetFps(0) == 60);
        assert(ComputeEcoTargetFps(144) == 60);
        assert(ComputeEcoTargetFps(45) == 45);

        int core_o = 350, mem_o = -800;
        SanitizeGpuClockOffsets(core_o, mem_o, -200, 250, -500, 1000);
        assert(core_o == 250 && mem_o == -500);

        auto p_core = BuildPstates20OffsetPayload(nvapi_abi::kClockDomainCore, 150);
        assert(p_core.version == nvapi_abi::kPstates20VersionV2);
        assert(p_core.num_pstates == 1 && p_core.num_clocks == 1);
        assert(p_core.pstates[0].pstate_id == 0);
        assert(p_core.pstates[0].clocks[0].domain_id == 0);
        assert(p_core.pstates[0].clocks[0].freq_delta_khz.value == 150000);

        nvapi_abi::NvPstates20InfoV2 mock_p20{};
        mock_p20.version = nvapi_abi::kPstates20VersionV2;
        mock_p20.is_editable = 1;
        mock_p20.num_pstates = 1;
        mock_p20.num_clocks = 2;
        mock_p20.pstates[0].pstate_id = 0;
        mock_p20.pstates[0].is_editable = 1;
        mock_p20.pstates[0].clocks[0].domain_id = nvapi_abi::kClockDomainCore;
        mock_p20.pstates[0].clocks[0].freq_delta_khz = {150000, -1000000, 1000000};
        mock_p20.pstates[0].clocks[1].domain_id = nvapi_abi::kClockDomainMemory;
        mock_p20.pstates[0].clocks[1].freq_delta_khz = {200000, -1000000, 3000000};
        auto ci = ParsePstates20ClockInfo(mock_p20);
        assert(ci.available && ci.editable);
        assert(ci.core_offset_mhz == 150 && ci.core_min_mhz == -1000 && ci.core_max_mhz == 1000);
        assert(ci.mem_offset_mhz == 200 && ci.mem_min_mhz == -1000 && ci.mem_max_mhz == 3000);
    }

    // 18. Native System Optimizer safety, deduplication, formatting & sandboxed scan/clean
    {
        assert(!IsSafeCleanupRoot(L""));
        assert(!IsSafeCleanupRoot(L"C:\\"));
        assert(!IsSafeCleanupRoot(L"C:\\Windows"));
        assert(!IsSafeCleanupRoot(L"C:\\Windows\\System32"));
        assert(!IsSafeCleanupRoot(L"C:\\Program Files"));
        assert(!IsSafeCleanupRoot(L"C:\\Users\\alice"));
        assert(!IsSafeCleanupRoot(L"C:\\Users\\alice\\..\\Windows"));
        assert(IsSafeCleanupRoot(L"C:\\Users\\alice\\AppData\\Local\\Temp"));
        assert(IsSafeCleanupRoot(L"C:\\hp\\footprints"));

        assert(IsProtectedProcessName(L"csrss.exe"));
        assert(IsProtectedProcessName(L"MsMpEng.exe"));
        assert(IsProtectedProcessName(L"dwm.exe"));
        assert(IsProtectedProcessName(L"audiodg.exe"));
        assert(IsProtectedProcessName(L"BadOmen-GUI.exe"));
        assert(!IsProtectedProcessName(L"notepad.exe"));

        auto dedup = DeduplicatePaths({
            L"C:\\Temp\\Cache\\", L"c:/temp/cache", L"C:\\Temp\\Other", L"C:\\TEMP\\OTHER\\"});
        assert(dedup.size() == 2);

        CleanCategory parsed_cat = CleanCategory::WinTemp;
        assert(ParseCleanCategoryKey(L"browsers", parsed_cat) && parsed_cat == CleanCategory::BrowserCache);
        assert(ParseCleanCategoryKey(L"steam", parsed_cat) && parsed_cat == CleanCategory::GameLaunchers);
        assert(ParseCleanCategoryKey(L"recycle", parsed_cat) && parsed_cat == CleanCategory::RecycleBin);
        assert(!ParseCleanCategoryKey(L"invalid_cat", parsed_cat));

        assert(FormatBytesHuman(0) == L"0 KB");
        assert(FormatBytesHuman(500) == L"< 1 KB");
        assert(FormatBytesHuman(2048) == L"2 KB");
        assert(FormatBytesHuman(5ULL * 1024ULL * 1024ULL) == L"5.0 MB");

        // Sandboxed scan + clean test on an isolated temp directory (never touches user files)
        wchar_t tmp_base[MAX_PATH]{};
        DWORD tlen = GetTempPathW(MAX_PATH, tmp_base);
        assert(tlen > 0 && tlen < MAX_PATH);
        std::wstring test_root = std::wstring(tmp_base) + L"badomen_opt_ut_" + std::to_wstring(GetCurrentProcessId());
        std::wstring sub_dir = test_root + L"\\nested";
        CreateDirectoryW(test_root.c_str(), nullptr);
        CreateDirectoryW(sub_dir.c_str(), nullptr);

        auto write_dummy = [](const std::wstring& path, const char* data, DWORD len, bool readonly) {
            HANDLE hf = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            assert(hf != INVALID_HANDLE_VALUE);
            DWORD wr = 0;
            WriteFile(hf, data, len, &wr, nullptr);
            CloseHandle(hf);
            if (readonly) SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_READONLY);
        };
        write_dummy(test_root + L"\\a.tmp", "1234567890", 10, false);
        write_dummy(sub_dir + L"\\b.tmp", "12345", 5, true);  // read-only file must still clean cleanly

        uint64_t sb = 0, sf = 0;
        ScanDirectoryFast(test_root, sb, sf);
        assert(sf == 2 && sb == 15);

        uint64_t fb = 0, df = 0, skf = 0;
        CleanDirectoryFast(test_root, fb, df, skf);
        assert(df == 2 && fb == 15 && skf == 0);
        // Subdirectory pruned, root directory preserved
        assert(GetFileAttributesW(sub_dir.c_str()) == INVALID_FILE_ATTRIBUTES);
        assert(GetFileAttributesW(test_root.c_str()) != INVALID_FILE_ATTRIBUTES);
        RemoveDirectoryW(test_root.c_str());
    }

    // 19. Multi-Profile Fan Curve Bank & JSON Import / Export round-trip
    {
        auto bank = GetDefaultFanCurveBank();
        assert(bank.active_slot == 1 && bank.slots[0].name == L"Quiet" && bank.slots[2].name == L"Gaming");
        assert(SanitizeProfileName(L"  Silent \"Work\" [1] ", L"Fallback") == L"Silent Work 1");
        assert(SanitizeProfileName(L"   ", L"Fallback") == L"Fallback");

        // Single profile JSON export -> import round-trip
        FanCurveProfile custom{L"Night Coding", {{{42, 10}, {56, 22}, {68, 40}, {79, 68}, {88, 95}}}};
        std::string single_json = SerializeFanCurveProfileJson(custom);
        auto parsed_single = ParseFanCurveImportText(single_json);
        assert(parsed_single.ok && !parsed_single.is_bundle);
        assert(parsed_single.single.name == L"Night Coding");
        assert(parsed_single.single.points == custom.points);

        // 4-profile bundle JSON export -> import round-trip
        bank.slots[3] = custom;
        bank.active_slot = 3;
        std::string bundle_json = SerializeFanCurveBankJson(bank);
        auto parsed_bundle = ParseFanCurveImportText(bundle_json);
        assert(parsed_bundle.ok && parsed_bundle.is_bundle);
        assert(parsed_bundle.bundle.active_slot == 3);
        assert(parsed_bundle.bundle.slots[3].name == L"Night Coding");
        assert(parsed_bundle.bundle.slots[3].points == custom.points);

        // Compact text fallback + invalid input rejection + file I/O round-trip
        auto parsed_compact = ParseFanCurveImportText("40:20,55:35,68:55,78:80,88:100");
        assert(parsed_compact.ok && !parsed_compact.is_bundle);
        assert(parsed_compact.single.points == GetFanCurvePreset(FanCurvePreset::Balanced));
        assert(!ParseFanCurveImportText("{ invalid json").ok);
        assert(!ParseFanCurveImportText("").ok);

        wchar_t tmp_base[MAX_PATH]{};
        assert(GetTempPathW(MAX_PATH, tmp_base) > 0);
        std::wstring curve_file = std::wstring(tmp_base) + L"badomen_curve_ut_" +
                                  std::to_wstring(GetCurrentProcessId()) + L".json";
        std::wstring io_err;
        assert(ExportFanCurveFile(curve_file, bundle_json, io_err));
        FanCurveImportResult file_res{};
        assert(ImportFanCurveFile(curve_file, file_res, io_err));
        assert(file_res.ok && file_res.is_bundle && file_res.bundle.slots[3].name == L"Night Coding");
        DeleteFileW(curve_file.c_str());
    }

    // 20. Build ID date formatting ("1108" + YYMMDD)
    assert(BuildIdFromDate("Dec 29 2026") == L"1108261229");
    assert(BuildIdFromDate("Jan  5 2027") == L"1108270105");
    assert(GetAppBuildId().size() == 10 && GetAppBuildId().rfind(L"1108", 0) == 0);

    // 21. HP / OMEN service, process, task & UWP background control classifiers
    {
        assert(IsTargetHpServiceName(L"HPOmenCap"));
        assert(IsTargetHpServiceName(L"HpTouchpointAnalyticsService"));
        assert(IsTargetHpServiceName(L"hpapphelpercap"));
        assert(IsTargetHpServiceName(L"HPSysInfoCap"));
        assert(IsTargetHpServiceName(L"HPNetworkCap"));
        assert(IsTargetHpServiceName(L"HPDiagsCap"));
        assert(IsTargetHpServiceName(L"HPAudioAnalytics"));
        // Must NEVER match kernel drivers, audio services, or HP printers
        assert(!IsTargetHpServiceName(L"WmiAcpi"));
        assert(!IsTargetHpServiceName(L"OMENLighting"));
        assert(!IsTargetHpServiceName(L"HPCustomCapDriver"));
        assert(!IsTargetHpServiceName(L"HPOmenCustomCapDriver"));
        assert(!IsTargetHpServiceName(L"RtkAudioUniversalService"));
        assert(!IsTargetHpServiceName(L"DtsApo4Service"));
        assert(!IsTargetHpServiceName(L"HPSLPSVC"));

        assert(IsTargetHpProcessName(L"OmenCommandCenterBackground.exe"));
        assert(IsTargetHpProcessName(L"HP.Omen.OmenCommandCenter.exe"));
        assert(IsTargetHpProcessName(L"HP.Omen.Application.Background.Tasks.Container.exe"));
        assert(IsTargetHpProcessName(L"TouchpointAnalyticsClientService.exe"));
        assert(IsTargetHpProcessName(L"BridgeCommunication.exe"));
        assert(IsTargetHpProcessName(L"AppHelperCap.exe"));
        assert(IsTargetHpProcessName(L"SysInfoCap.exe"));
        assert(!IsTargetHpProcessName(L"badomen-gui.exe"));
        assert(!IsTargetHpProcessName(L"explorer.exe"));

        assert(IsTargetOmenTaskName(L"\\OmenOverlay-sid-S-1-5-21-1000"));
        assert(IsTargetOmenTaskName(L"KeyboardRemap-sid-S-1-5-21-1000"));
        assert(!IsTargetOmenTaskName(L"\\BadOmenTray"));

        assert(IsTargetHpUwpPackage(L"AD2F1837.OMENCommandCenter_v10z8vjag6ke6"));
        assert(IsTargetHpUwpPackage(L"AD2F1837.OMENLightStudio_v10z8vjag6ke6"));
        assert(IsTargetHpUwpPackage(L"AD2F1837.myHP_v10z8vjag6ke6"));
        assert(!IsTargetHpUwpPackage(L"Microsoft.WindowsStore_8wekyb3d8bbwe"));

        OfficialHubStatus hs{};
        assert(hs.IsEffectivelyDisabled());
        hs.enabled_hp_services = 1;
        assert(!hs.IsEffectivelyDisabled());
        hs.enabled_hp_services = 0;
        hs.uwp_bg_active = true;
        assert(!hs.IsEffectivelyDisabled());
        hs.uwp_bg_active = false;
        assert(hs.IsEffectivelyDisabled());
    }

    // 22. Phase 2 safety & regression coverage (Optimizer, Cooling, Power, Config, Automation, RGB, Version)
    {
        // 22a. Optimizer hardened root safety, nested dedup, cancel flag, and junction/reparse-point skip
        assert(!IsSafeCleanupRoot(L"\\\\server\\share\\temp"));
        assert(!IsSafeCleanupRoot(L"\\\\?\\C:\\Temp\\sub"));
        assert(!IsSafeCleanupRoot(L"1:\\Temp\\sub"));
        assert(!IsSafeCleanupRoot(L"D:\\Work"));
        assert(!IsSafeCleanupRoot(L"C:\\ab"));
        assert(IsSafeCleanupRoot(L"C:\\Temp"));
        assert(IsSafeCleanupRoot(L"D:\\tmp"));
        assert(!IsSafeCleanupRoot(L"C:\\Windows\\System32\\drivers"));
        assert(!IsSafeCleanupRoot(L"C:\\Windows\\WinSxS\\Temp"));
        assert(!IsSafeCleanupRoot(L"C:\\Users\\alice\\"));
        assert(!IsSafeCleanupRoot(L"C:\\Users\\alice\\Desktop"));
        assert(!IsSafeCleanupRoot(L"C:\\Users\\alice\\Documents\\Notes"));
        assert(!IsSafeCleanupRoot(L"C:\\Users\\alice\\AppData\\Local"));
        assert(!IsSafeCleanupRoot(L"C:\\Users\\alice\\AppData\\Local\\Microsoft\\TokenBroker\\Cache"));
        assert(!IsSafeCleanupRoot(L"C:\\hp\\footprints."));
        assert(!IsSafeCleanupRoot(L"C:\\hp\\footprints "));
        assert(!IsSafeCleanupRoot(L"C:\\hp\\.\\footprints"));

        auto nested_dedup = DeduplicatePaths({
            L"C:\\Temp\\Cache\\Sub\\Deep",
            L"C:\\Temp\\Cache",
            L"C:\\Temp\\Cache2",
            L"c:/temp/cache/sub"});
        assert(nested_dedup.size() == 2);
        assert(nested_dedup[0] == L"C:\\Temp\\Cache");
        assert(nested_dedup[1] == L"C:\\Temp\\Cache2");

        // Cancel flag marks scan/clean summaries invalid
        std::atomic<bool> pre_cancel{true};
        auto c_scan = ScanOptimizerTargets(kDefaultCleanMask, &pre_cancel);
        assert(!c_scan.valid);
        auto c_clean = CleanOptimizerTargets(kDefaultCleanMask, &pre_cancel);
        assert(!c_clean.valid);

        // Directory junction / reparse-point safety (nested child AND direct root)
        wchar_t tmp_base[MAX_PATH]{};
        DWORD tlen = GetTempPathW(MAX_PATH, tmp_base);
        assert(tlen > 0 && tlen < MAX_PATH);
        std::wstring pid_s = std::to_wstring(GetCurrentProcessId());
        std::wstring j_root = std::wstring(tmp_base) + L"badomen_junc_root_" + pid_s;
        std::wstring j_outside = std::wstring(tmp_base) + L"badomen_junc_outside_" + pid_s;
        std::wstring j_link = j_root + L"\\link_out";
        std::wstring j_sentinel = j_outside + L"\\keep_me.txt";
        CreateDirectoryW(j_root.c_str(), nullptr);
        CreateDirectoryW(j_outside.c_str(), nullptr);
        CreateDirectoryW(j_link.c_str(), nullptr);
        {
            HANDLE hf = CreateFileW(j_sentinel.c_str(), GENERIC_WRITE, 0, nullptr,
                                    CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            assert(hf != INVALID_HANDLE_VALUE);
            DWORD wr = 0;
            WriteFile(hf, "SAFE_DATA", 9, &wr, nullptr);
            CloseHandle(hf);
        }
        {
            std::wstring sub_name = L"\\??\\" + j_outside;
            const WORD sub_bytes = static_cast<WORD>(sub_name.size() * sizeof(wchar_t));
            const WORD print_bytes = static_cast<WORD>(j_outside.size() * sizeof(wchar_t));
            const WORD print_off = static_cast<WORD>(sub_bytes + sizeof(wchar_t));
            const WORD data_len = static_cast<WORD>(8 + print_off + print_bytes + sizeof(wchar_t));
            std::vector<uint8_t> rbuf(static_cast<size_t>(8 + data_len), 0);
            DWORD tag = IO_REPARSE_TAG_MOUNT_POINT;
            WORD sub_off = 0;
            std::memcpy(rbuf.data() + 0, &tag, 4);
            std::memcpy(rbuf.data() + 4, &data_len, 2);
            std::memcpy(rbuf.data() + 8, &sub_off, 2);
            std::memcpy(rbuf.data() + 10, &sub_bytes, 2);
            std::memcpy(rbuf.data() + 12, &print_off, 2);
            std::memcpy(rbuf.data() + 14, &print_bytes, 2);
            std::memcpy(rbuf.data() + 16, sub_name.data(), sub_bytes);
            std::memcpy(rbuf.data() + 16 + print_off, j_outside.data(), print_bytes);

            HANDLE hdir = CreateFileW(j_link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            assert(hdir != INVALID_HANDLE_VALUE);
            DWORD ret_bytes = 0;
            BOOL ok_junc = DeviceIoControl(hdir, FSCTL_SET_REPARSE_POINT, rbuf.data(),
                                           static_cast<DWORD>(rbuf.size()), nullptr, 0, &ret_bytes, nullptr);
            CloseHandle(hdir);
            if (ok_junc) {
                DWORD jattr = GetFileAttributesW(j_link.c_str());
                assert(jattr != INVALID_FILE_ATTRIBUTES && (jattr & FILE_ATTRIBUTE_REPARSE_POINT) != 0);

                uint64_t jb = 0, jf = 0;
                ScanDirectoryFast(j_root, jb, jf);
                assert(jf == 0 && jb == 0);
                ScanDirectoryFast(j_link, jb, jf);
                assert(jf == 0 && jb == 0);

                uint64_t fb = 0, df = 0, skf = 0;
                CleanDirectoryFast(j_root, fb, df, skf);
                assert(df == 0 && fb == 0);
                assert(GetFileAttributesW(j_sentinel.c_str()) != INVALID_FILE_ATTRIBUTES);

                CleanDirectoryFast(j_link, fb, df, skf);
                assert(df == 0 && fb == 0);
                assert(GetFileAttributesW(j_sentinel.c_str()) != INVALID_FILE_ATTRIBUTES);
            }
        }
        RemoveDirectoryW(j_link.c_str());
        RemoveDirectoryW(j_root.c_str());
        DeleteFileW(j_sentinel.c_str());
        RemoveDirectoryW(j_outside.c_str());

        // 22b. Cooling & FanTable safety fixes (zero-sensor fail-safe, 80C idle exit, 95/88/54C safety, unsorted/zero rows)
        std::vector<uint8_t> unsorted_ft(32, 0);
        unsorted_ft[0] = 2;
        unsorted_ft[1] = 0;
        unsorted_ft[2] = 0;  unsorted_ft[3] = 0;  unsorted_ft[4] = 20;  // zero-fan row with nonzero dB -> filtered
        unsorted_ft[5] = 48; unsorted_ft[6] = 48; unsorted_ft[7] = 52;
        unsorted_ft[8] = 20; unsorted_ft[9] = 18; unsorted_ft[10] = 31;
        unsorted_ft[11] = 34; unsorted_ft[12] = 32; unsorted_ft[13] = 41;
        FanTable ft_sorted = ParseFanTable(unsorted_ft);
        assert(ft_sorted.valid() && ft_sorted.rows.size() == 3);
        assert(ft_sorted.MinFan0Level() == 20 && ft_sorted.MaxFan0Level() == 48);

        // 3-fan OMEN table & invalid num_fans rejection
        std::vector<uint8_t> ft3_raw(32, 0);
        ft3_raw[0] = 3; ft3_raw[1] = 0;
        ft3_raw[2] = 22; ft3_raw[3] = 20; ft3_raw[4] = 16; ft3_raw[5] = 34;
        ft3_raw[6] = 45; ft3_raw[7] = 43; ft3_raw[8] = 30; ft3_raw[9] = 50;
        FanTable ft3 = ParseFanTable(ft3_raw);
        assert(ft3.valid() && ft3.num_fans == 3);
        auto lv3 = FanLevelsForCpuRpm(ft3, 30);
        assert(lv3.size() == 3 && lv3[0] == 30 && lv3[1] == 28 && lv3[2] == 16);
        assert(!ParseFanTable({0, 0, 20, 30}).valid());
        assert(!ParseFanTable({7, 0, 20, 20, 20, 20, 20, 20, 20, 40}).valid());

        // SwFanController zero-sensor fail-safe, 80C raw CPU idle exit, 95/88/54C emergency overrides, 2-tick cadence
        SwFanController sw_safe;
        auto d_nosensor = sw_safe.Update(ThermalProfile::Balanced, ft_sorted, -1, -1, -1, true);
        assert(!d_nosensor.idle_mode && d_nosensor.target_pct >= 50);
        assert(std::wstring(d_nosensor.driver_sensor) == L"Safety");
        assert(d_nosensor.target_cpu_level >= ft_sorted.MinFan0Level());

        // Empty FanTable returns 0 level without crashing
        SwFanController sw_empty;
        FanTable empty_ft{};
        auto d_empty = sw_empty.Update(ThermalProfile::Balanced, empty_ft, -1, -1, -1, true);
        assert(d_empty.target_pct >= 50 && d_empty.target_cpu_level == 0);

        // Balanced idle -> sudden 80 C raw CPU exits idle immediately with >= step-1 fan speed
        SwFanController sw_idle_exit;
        auto d_i0 = sw_idle_exit.Update(ThermalProfile::Balanced, ft_sorted, 45, 38, 32, true);
        assert(d_i0.idle_mode && d_i0.target_pct == 0);
        auto d_i1 = sw_idle_exit.Update(ThermalProfile::Balanced, ft_sorted, 80, 38, 32, false);
        assert(!d_i1.idle_mode && d_i1.target_pct >= 40 && d_i1.target_cpu_level >= ft_sorted.MinFan0Level());

        // Instantaneous emergency overrides: CPU >= 95, GPU >= 88, IR >= 54
        SwFanController sw_em;
        auto d_em_cpu = sw_em.Update(ThermalProfile::Balanced, ft_sorted, 95, 50, 35, false);
        assert(d_em_cpu.target_pct == 100 && std::wstring(d_em_cpu.driver_sensor) == L"Safety");
        sw_em.Reset();
        auto d_em_gpu = sw_em.Update(ThermalProfile::Balanced, ft_sorted, 50, 88, 35, false);
        assert(d_em_gpu.target_pct == 100 && std::wstring(d_em_gpu.driver_sensor) == L"Safety");
        sw_em.Reset();
        auto d_em_ir = sw_em.Update(ThermalProfile::Balanced, ft_sorted, 50, 50, 54, false);
        assert(d_em_ir.target_pct == 100 && std::wstring(d_em_ir.driver_sensor) == L"Safety");

        // 2-tick cadence when force_step == false + GPU D3 sleep reset
        SwFanController sw_cad;
        auto d_c0 = sw_cad.Update(ThermalProfile::Unleashed, ft_sorted, 55, 76, 34, false);  // evals tick 0
        auto d_c1 = sw_cad.Update(ThermalProfile::Unleashed, ft_sorted, 55, -1, 34, false);  // tick 1 holds cached pct
        assert(d_c1.target_pct == d_c0.target_pct);
        auto d_c2 = sw_cad.Update(ThermalProfile::Unleashed, ft_sorted, 55, -1, 34, false);  // tick 2 evals w/o GPU
        assert(d_c2.target_pct < d_c0.target_pct);

        // FanCurveController: zero-sensor fail-safe, IR >= 52C emergency, GPU D3 sleep clear
        FanCurveController fc_safe;
        assert(fc_safe.UpdateSensors(zero_curve, -1, -1, -1) >= 50);
        fc_safe.Reset();
        assert(fc_safe.UpdateSensors(bal, 45, 40, 52) == 100);
        assert(fc_safe.UpdateSensors(bal, 45, 40, 35) < 100);  // ramps down cleanly after IR drops
        fc_safe.Reset();
        uint8_t gpu_hot_pct = fc_safe.UpdateSensors(bal, 45, 82, 35);
        assert(gpu_hot_pct >= 80);
        uint8_t gpu_sleep_pct = fc_safe.UpdateSensors(bal, 45, -1, 35);
        assert(gpu_sleep_pct < gpu_hot_pct);

        // SanitizeFanCurve, MoveFanCurvePoint downward push + OOB index, strict ParseFanCurve
        FanCurvePoints messy{{{95, 90}, {10, 50}, {50, 20}, {51, 10}, {120, 120}}};
        SanitizeFanCurve(messy);
        for (size_t i = 0; i < kFanCurvePointCount; ++i) {
            assert(messy[i].temp_c >= kFanCurveMinTempC && messy[i].temp_c <= kFanCurveMaxTempC);
            assert(messy[i].fan_pct <= 100);
            if (i > 0) {
                assert(messy[i].temp_c >= messy[i - 1].temp_c + kFanCurveMinTempGapC);
                assert(messy[i].fan_pct >= messy[i - 1].fan_pct);
            }
        }
        FanCurvePoints moved = bal;
        MoveFanCurvePoint(moved, 3, 75, 25);  // pulls earlier points down to <= 25
        assert(moved[3].fan_pct == 25 && moved[2].fan_pct == 25 && moved[1].fan_pct == 25);
        FanCurvePoints snap_before = moved;
        MoveFanCurvePoint(moved, 99, 50, 50);  // OOB no-op
        assert(moved == snap_before);
        FanCurvePoints bad_curve{};
        assert(!ParseFanCurve(L"40:20,55:35,68:55,78:80,88:100,92:100", bad_curve));
        assert(!ParseFanCurve(L"40:20x,55:35,68:55,78:80,88:100", bad_curve));

        // 22c. BIOS protocol safety boundaries (sparse fan roles, under-100W PSU, 1-byte clamp, CleanCreek)
        std::vector<uint8_t> sparse_roles(16, 0);
        sparse_roles[0] = 0x01;  // slot0=CPU, slot1=Unsupported (preserved!)
        sparse_roles[1] = 0x43;  // slot2=Exhaust, slot3=Pump
        auto sroles = DecodeFanRoles(sparse_roles);
        assert(sroles.size() == 4);
        assert(sroles[0] == FanRole::Cpu && sroles[1] == FanRole::Unsupported &&
               sroles[2] == FanRole::Exhaust && sroles[3] == FanRole::Pump);

        BiosPowerLimits pl_usbc{150, 180, 280, 300};
        SanitizeBiosPowerLimits(pl_usbc, 65, false);
        assert(pl_usbc.pl1_watts <= 35 && pl_usbc.pl2_watts <= 65 && pl_usbc.pl4_watts <= 254 && pl_usbc.icc_max_amps == 240);
        BiosPowerLimits pl_zero{0, 0, 0, 0};
        SanitizeBiosPowerLimits(pl_zero, 0, false);
        assert(pl_zero.pl1_watts == 15 && pl_zero.pl2_watts == 25 && pl_zero.pl4_watts == 60 && pl_zero.icc_max_amps == 60);

        auto p1_clamp = EncodePowerLimits1Byte(255, 255, false);
        assert(p1_clamp[0] == 254 && p1_clamp[1] == 254);  // never collides with 0xFF skip sentinel
        auto p1_amd0 = EncodePowerLimits1Byte(65, 0, false);
        assert(p1_amd0[0] == 65 && p1_amd0[1] == 65);
        assert(EncodePl41Byte(255)[2] == 254);
        assert(EncodeConcurrentTdp1Byte(255)[3] == 254);
        assert(EncodeBrightnessByte(true, 0) == 0xE4);
        assert(EncodeBrightnessByte(true, 150) == 0xE4);

        auto cc_clamp = EncodeCleanCreekStartLevels(0, 0x03, 5);
        assert(cc_clamp.size() == 2 && cc_clamp[0] == (0x80u | 15u) && cc_clamp[1] == (0x80u | 15u));
        auto cc_none = EncodeCleanCreekStartLevels(2, 0x00, 30);
        assert(cc_none.size() == 2 && cc_none[0] == 0xFFu && cc_none[1] == 0xFFu);

        std::wstring cc_blind_reason;
        assert(!CheckCleanCreekSafety(true, -1, -1, -1, cc_blind_reason));  // refuse blind reverse spin
        assert(CheckCleanCreekSafety(true, 55, -1, -1, cc_blind_reason));

        assert(ConvertAcpiKelvinToCelsius(std::numeric_limits<double>::quiet_NaN()) == -1);
        assert(ConvertAcpiKelvinToCelsius(std::numeric_limits<double>::infinity()) == -1);

        // 22d. AdaptivePowerGovernor regression tests (D3 sleep reset, GPU throttle recovery, CPU throttle, Balanced IR, VRM, max_fan)
        {
            AdaptivePowerConfig gcfg{};
            gcfg.enabled = true;
            gcfg.unleashed_surface_temp_c = 50;
            gcfg.max_battery_drain_pct = 20;

            AdaptivePowerGovernor gov;
            GpuPowerState unl_gp = GpuPowerForProfile(ThermalProfile::Unleashed);
            gov.Reset(ThermalProfile::Unleashed, 80, 105, unl_gp);

            AdaptivePowerInputs gin{};
            gin.profile = ThermalProfile::Unleashed;
            gin.on_ac_power = true;
            gin.shipping_adapter_watts = 230;
            gin.default_concurrent_tdp = 45;
            gin.cpu_temp_c = 70;
            gin.gpu_temp_c = 62;
            gin.gpu_util_pct = 85;
            gin.gpu_power_watts = 140.0;
            gin.ir_temp_c = 38;
            gin.battery_pct = 100;

            // GPU heavy draw caps CPU PL1 -> dGPU D3 sleep (-1.0) immediately clears stale GPU EWMA
            auto gs1 = gov.Step(gcfg, gin, false);
            assert(gs1.clip_reason == PowerClipReason::GpuPowerShare && gs1.active_pl1_watts == 45);
            gin.gpu_power_watts = -1.0;
            gin.gpu_util_pct = -1;
            auto gs2 = gov.Step(gcfg, gin, false);
            assert(gov.EwmaGpuPowerWatts() == 0.0 && gs2.clip_reason == PowerClipReason::None && gs2.upper_bound_watts == 80);

            // Low-wattage adapter clears -> GPU cTGP/PPAB restores automatically
            gin.low_wattage_adapter = true;
            auto gl1 = gov.Step(gcfg, gin, false);
            assert(gl1.write_gpu_power && !gl1.gpu_power.ctgp && !gl1.gpu_power.ppab);
            gin.low_wattage_adapter = false;
            auto gl2 = gov.Step(gcfg, gin, false);
            assert(gl2.write_gpu_power && gl2.gpu_power.ctgp && gl2.gpu_power.ppab && gl2.gpu_power.gps == 87);

            // Balanced IR overheat drops GPS=78 -> AC unplug + replug restores Balanced GPS=87 + PPAB=true
            GpuPowerState bal_gp = GpuPowerForProfile(ThermalProfile::Balanced);
            gov.Reset(ThermalProfile::Balanced, 55, 75, bal_gp);
            gin.profile = ThermalProfile::Balanced;
            gin.ir_temp_c = 55;
            auto gbir = gov.Step(gcfg, gin, true);
            assert(gbir.write_gpu_power && !gbir.gpu_power.ctgp && !gbir.gpu_power.ppab && gbir.gpu_power.gps == 78);
            gin.on_ac_power = false;
            gov.Step(gcfg, gin, false);
            gin.on_ac_power = true;
            gin.ir_temp_c = 38;
            auto gbrec = gov.Step(gcfg, gin, true);
            assert(gbrec.write_gpu_power && !gbrec.gpu_power.ctgp && gbrec.gpu_power.ppab && gbrec.gpu_power.gps == 87);

            // max_fan_on preserves PPAB during Unleashed IR overheat
            gov.Reset(ThermalProfile::Unleashed, 80, 105, unl_gp);
            gin.profile = ThermalProfile::Unleashed;
            gin.max_fan_on = true;
            gin.ir_temp_c = 51;
            auto gmf = gov.Step(gcfg, gin, true);
            assert(gmf.ir_clipped && !gmf.write_gpu_power);
            gin.max_fan_on = false;

            // Sustained CPU thermal throttling (3 ticks) steps PL1 down 1W & holds CpuThermal reason
            gov.Reset(ThermalProfile::Unleashed, 80, 105, unl_gp);
            gin.ir_temp_c = 38;
            gin.bios_throttling = true;
            gov.Step(gcfg, gin, false);
            gov.Step(gcfg, gin, false);
            auto gthr3 = gov.Step(gcfg, gin, false);
            assert(gthr3.write_pl1 && gthr3.pl1_watts == 79 && gthr3.clip_reason == PowerClipReason::CpuThermal);
            auto gthr4 = gov.Step(gcfg, gin, false);
            assert(gthr4.clip_reason == PowerClipReason::CpuThermal);
            gin.bios_throttling = false;

            // VRM PL4 cap skipped when default_pl4_watts <= 110 (no redundant write)
            gov.Reset(ThermalProfile::Performance, 60, 85, unl_gp);
            gin.profile = ThermalProfile::Performance;
            gin.is_intel = true;
            gin.default_pl4_watts = 110;
            gin.vrm_temp_c = 98;
            auto gvrm_noop = gov.Step(gcfg, gin, false);
            assert(!gvrm_noop.write_pl4 && !gvrm_noop.vrm_overheating);

            // Disabled governor emits zero writes
            gcfg.enabled = false;
            gin.vrm_temp_c = 99;
            gin.default_pl4_watts = 160;
            auto gdis = gov.Step(gcfg, gin, true);
            assert(!gdis.write_pl1 && !gdis.write_gpu_power && !gdis.write_pl4);
        }

        // 22e. Config atomic INI persistence (LoadAppConfigFromPath / SaveAppConfigToPath)
        {
            std::wstring cfg_path = std::wstring(tmp_base) + L"badomen_cfg_ut_" + pid_s + L".ini";
            DeleteFileW(cfg_path.c_str());

            // Pre-seed auxiliary & worker-owned keys plus negative power limits + legacy fan curve
            std::string seed =
                "[OfficialHubBackup]\r\n"
                "Disabled=1\r\n"
                "SvcStart_HPOmenCap=2\r\n"
                "[CleanCreek]\r\n"
                "Active=1\r\n"
                "[GpuTuning]\r\n"
                "EcoFpsCapActive=1\r\n"
                "SavedPreEcoFps=144\r\n"
                "CoreOffsetMhz=-125\r\n"
                "MemOffsetMhz=-300\r\n"
                "[BiosPower]\r\n"
                "Pl1Watts=-50\r\n"
                "Pl2Watts=-10\r\n"
                "Pl4Watts=-5\r\n"
                "IccMaxAmps=-1\r\n"
                "[FanCurve]\r\n"
                "Points=42:15,56:32,68:50,79:76,88:98\r\n"
                "[Automation]\r\n"
                "GameBoostExes=\r\n";
            {
                HANDLE hf = CreateFileW(cfg_path.c_str(), GENERIC_WRITE, 0, nullptr,
                                        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                assert(hf != INVALID_HANDLE_VALUE);
                DWORD wr = 0;
                WriteFile(hf, seed.data(), static_cast<DWORD>(seed.size()), &wr, nullptr);
                CloseHandle(hf);
            }

            AppConfig loaded{};
            assert(LoadAppConfigFromPath(cfg_path, loaded));
            assert(loaded.clean_creek_dirty);
            assert(loaded.gpu_tuning.eco_fps_cap_active && loaded.gpu_tuning.saved_pre_eco_fps == 144);
            assert(loaded.gpu_tuning.core_offset_mhz == -125 && loaded.gpu_tuning.mem_offset_mhz == -300);
            assert(loaded.bios_power.pl1_watts == 15 && loaded.bios_power.pl2_watts == 25 &&
                   loaded.bios_power.pl4_watts == 60 && loaded.bios_power.icc_max_amps == 60);
            assert(loaded.fan_curve_bank.active_slot == 3);
            assert(loaded.fan_curve_points[0].temp_c == 42 && loaded.fan_curve_points[4].fan_pct == 98);
            assert(loaded.automation.game_boost_exes.empty());

            // SaveAppConfigToPath must NOT clobber worker-owned EcoFpsCapActive/SavedPreEcoFps, [OfficialHubBackup], or [CleanCreek]
            loaded.gpu_tuning.eco_fps_cap_active = false;
            loaded.gpu_tuning.saved_pre_eco_fps = 0;
            loaded.thermal_profile = ThermalProfile::Performance;
            loaded.rgb_effect = RgbEffect::CyberWave;
            assert(SaveAppConfigToPath(cfg_path, loaded));

            AppConfig reloaded{};
            assert(LoadAppConfigFromPath(cfg_path, reloaded));
            assert(reloaded.thermal_profile == ThermalProfile::Performance);
            assert(reloaded.rgb_effect == RgbEffect::CyberWave);
            assert(reloaded.gpu_tuning.core_offset_mhz == -125 && reloaded.gpu_tuning.mem_offset_mhz == -300);
            assert(reloaded.gpu_tuning.eco_fps_cap_active && reloaded.gpu_tuning.saved_pre_eco_fps == 144);
            assert(reloaded.clean_creek_dirty);
            assert(reloaded.automation.game_boost_exes.empty());
            assert(GetPrivateProfileIntW(L"OfficialHubBackup", L"Disabled", 0, cfg_path.c_str()) == 1);
            assert(GetPrivateProfileIntW(L"OfficialHubBackup", L"SvcStart_HPOmenCap", 0, cfg_path.c_str()) == 2);
            DeleteFileW(cfg_path.c_str());
        }

        // 22f. AutomationEngine AC->Battery boost restore, bios_ready gating, live boost profile switch, quote stripping
        {
            std::wstring qcsv = L"cs2.exe;";
            assert(AddExeToWatchList(qcsv, L" \"C:\\Games\\Halo.exe\" "));
            auto qlist = ParseExeWatchList(qcsv);
            assert(qlist.size() == 2 && qlist[0] == L"cs2.exe" && qlist[1] == L"halo.exe");

            AutomationConfig auto_cfg2{};
            auto_cfg2.auto_eco_on_battery = false;
            auto_cfg2.auto_hz_on_battery = false;
            auto_cfg2.game_boost_enabled = true;
            auto_cfg2.game_boost_profile = ThermalProfile::Performance;

            AutomationEngine eng;
            AutomationInputs ain{};
            ain.on_ac_power = true;
            ain.current_profile = ThermalProfile::Balanced;
            ain.bios_ready = false;
            ain.running_game_exe = L"cs2.exe";

            // bios_ready == false must not latch game_boost_active_
            auto r0 = eng.Evaluate(auto_cfg2, ain);
            assert(!r0.change_profile && !eng.IsGameBoostActive());

            ain.bios_ready = true;
            auto r1 = eng.Evaluate(auto_cfg2, ain);
            assert(r1.change_profile && r1.target_profile == ThermalProfile::Performance && eng.IsGameBoostActive());
            ain.current_profile = ThermalProfile::Performance;

            // Live change of game_boost_profile while game running applies immediately
            auto_cfg2.game_boost_profile = ThermalProfile::Unleashed;
            auto r2 = eng.Evaluate(auto_cfg2, ain);
            assert(r2.change_profile && r2.target_profile == ThermalProfile::Unleashed);
            ain.current_profile = ThermalProfile::Unleashed;

            // AC -> Battery with auto_eco_on_battery == false restores pre-boost Balanced instead of keeping Unleashed
            ain.on_ac_power = false;
            auto r3 = eng.Evaluate(auto_cfg2, ain);
            assert(r3.change_profile && r3.target_profile == ThermalProfile::Balanced && !eng.IsGameBoostActive());
        }

        // 22g. RGB animation edge cases & BuildIdFromDate bounds safety
        {
            RgbEffect eff_sp = RgbEffect::Static;
            assert(ParseRgbEffect(L"Rainbow Wave", eff_sp) && eff_sp == RgbEffect::RainbowWave);
            assert(ParseRgbEffect(L"Thermal Vitals", eff_sp) && eff_sp == RgbEffect::ThermalVitals);
            assert(ParseRgbEffect(L"  cyber-wave ", eff_sp) && eff_sp == RgbEffect::CyberWave);

            // 1-zone Victus Scanner falls back from black zones[3] to zones[0]
            RgbAnimConfig sc_1z{};
            sc_1z.effect = RgbEffect::Scanner;
            sc_1z.base_colors.zones.fill({0, 0, 0});
            sc_1z.base_colors.zones[0] = {0, 200, 255};
            FourZoneColors sc1_frame = EvaluateRgbAnimation(sc_1z, 0.0);
            assert(sc1_frame.zones[2].r == 0 && sc1_frame.zones[2].b > sc1_frame.zones[2].r);

            // Missing telemetry (<= 0 C) in ThermalVitals uses neutral slate-blue, distinct from 40 C deep blue
            RgbAnimConfig tv_na{};
            tv_na.effect = RgbEffect::ThermalVitals;
            tv_na.thermal_temp_c = -1;
            FourZoneColors tv_missing = EvaluateRgbAnimation(tv_na, 0.0);
            assert(tv_missing.zones[0].r > 0 && tv_missing.zones[0].b > tv_missing.zones[0].r);

            // BuildIdFromDate bounds safety on null, empty, short, and malformed inputs
            assert(BuildIdFromDate(nullptr) == L"1108000000");
            assert(BuildIdFromDate("") == L"1108000000");
            assert(BuildIdFromDate("Jan 1") == L"1108000000");
            assert(BuildIdFromDate("Jan XX 2026") == L"1108000000");
        }
    }

    std::cout << "All BadOmen protocol, animation, fan curve, automation, power limit, CleanCreek, NVAPI, Optimizer, Hub & DDC/CI tests passed.\n";
    return 0;
}
