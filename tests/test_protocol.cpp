#include "../src/omen_hw.h"
#include "../src/rgb_anim.h"
#include "../src/telemetry.h"
#include "../src/wmi_bios.h"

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

    std::cout << "All BadOmen generic OMEN/Victus protocol & animation tests passed.\n";
    return 0;
}
