#include "omen_hw.h"

#include <algorithm>
#include <cmath>
#include <cwctype>

namespace badomen {

namespace {

std::wstring ToLower(std::wstring s) {
    for (wchar_t& ch : s) {
        ch = static_cast<wchar_t>(towlower(ch));
    }
    return s;
}

std::wstring ToUpper(std::wstring s) {
    for (wchar_t& ch : s) {
        ch = static_cast<wchar_t>(towupper(ch));
    }
    return s;
}

int HexNibble(wchar_t ch) {
    if (ch >= L'0' && ch <= L'9') return ch - L'0';
    if (ch >= L'a' && ch <= L'f') return 10 + (ch - L'a');
    if (ch >= L'A' && ch <= L'F') return 10 + (ch - L'A');
    return -1;
}

// 2020 OMEN/Victus board IDs that HP explicitly forces to ThermalPolicyVersion::V0.
bool IsForcedV0Board(const std::wstring& board_id) {
    std::wstring id = ToUpper(board_id);
    return id == L"8607" || id == L"8746" || id == L"8747" ||
           id == L"8748" || id == L"8749" || id == L"874A";
}

}  // namespace

const wchar_t* GpuModeName(GpuMode mode) {
    switch (mode) {
        case GpuMode::Hybrid:   return L"Hybrid";
        case GpuMode::Discrete: return L"Discrete";
        case GpuMode::Optimus:  return L"Optimus";
        case GpuMode::Uma:      return L"UMA";
        default:                return L"Unknown";
    }
}

const wchar_t* GpuModeDescription(GpuMode mode) {
    switch (mode) {
        case GpuMode::Hybrid:
            return L"Hybrid (iGPU + dGPU dynamic offload)";
        case GpuMode::Discrete:
            return L"Discrete (Dedicated GPU drives internal panel directly)";
        case GpuMode::Optimus:
            return L"Optimus / DDS (NVIDIA Advanced Optimus)";
        case GpuMode::Uma:
            return L"UMA / Eco (Integrated GPU only, dGPU off)";
        default:
            return L"Unknown";
    }
}

bool ParseGpuMode(const std::wstring& text, GpuMode& out) {
    std::wstring s = ToLower(text);
    if (s == L"hybrid" || s == L"0") {
        out = GpuMode::Hybrid;
        return true;
    }
    if (s == L"discrete" || s == L"dgpu" || s == L"1") {
        out = GpuMode::Discrete;
        return true;
    }
    if (s == L"optimus" || s == L"dds" || s == L"2") {
        out = GpuMode::Optimus;
        return true;
    }
    if (s == L"uma" || s == L"igpu" || s == L"eco" || s == L"3") {
        out = GpuMode::Uma;
        return true;
    }
    return false;
}

bool IsGpuModeSupported(uint8_t support_mask, GpuMode mode) {
    switch (mode) {
        case GpuMode::Uma:      return (support_mask & kGpuSupportUma) != 0;
        case GpuMode::Hybrid:   return (support_mask & kGpuSupportHybrid) != 0;
        case GpuMode::Discrete: return (support_mask & kGpuSupportDiscrete) != 0;
        case GpuMode::Optimus:  return (support_mask & kGpuSupportDds) != 0;
        default:                return false;
    }
}

std::wstring FormatGpuSupportMask(uint8_t mask) {
    if (mask == 0) return L"None";
    std::vector<const wchar_t*> names;
    if (mask & kGpuSupportUma)      names.push_back(L"UMA");
    if (mask & kGpuSupportHybrid)   names.push_back(L"Hybrid");
    if (mask & kGpuSupportDiscrete) names.push_back(L"Discrete");
    if (mask & kGpuSupportDds)      names.push_back(L"Optimus/DDS");
    std::wstring out;
    for (size_t i = 0; i < names.size(); ++i) {
        if (i > 0) out += L", ";
        out += names[i];
    }
    return out;
}

const wchar_t* ThermalPolicyVersionName(ThermalPolicyVersion ver) {
    return (ver == ThermalPolicyVersion::V1) ? L"V1 (Modern)" : L"V0 (Legacy)";
}

const wchar_t* ThermalProfileName(ThermalProfile profile) {
    switch (profile) {
        case ThermalProfile::Eco:         return L"Eco";
        case ThermalProfile::Cool:        return L"Cool";
        case ThermalProfile::Balanced:    return L"Balanced";
        case ThermalProfile::Performance: return L"Performance";
        case ThermalProfile::Quiet:       return L"Quiet";
        case ThermalProfile::Unleashed:   return L"Unleashed";
        default:                          return L"Unknown";
    }
}

bool ParseThermalProfile(const std::wstring& text, ThermalProfile& out) {
    std::wstring s = ToLower(text);
    if (s == L"eco" || s == L"battery") {
        out = ThermalProfile::Eco;
        return true;
    }
    if (s == L"cool") {
        out = ThermalProfile::Cool;
        return true;
    }
    if (s == L"quiet" || s == L"silent") {
        out = ThermalProfile::Quiet;
        return true;
    }
    if (s == L"balanced" || s == L"balance" || s == L"default" || s == L"normal") {
        out = ThermalProfile::Balanced;
        return true;
    }
    if (s == L"performance" || s == L"perf" || s == L"turbo" || s == L"gaming") {
        out = ThermalProfile::Performance;
        return true;
    }
    if (s == L"unleashed" || s == L"unleash" || s == L"extreme" || s == L"l8") {
        out = ThermalProfile::Unleashed;
        return true;
    }
    return false;
}

const wchar_t* FanRoleName(FanRole role) {
    switch (role) {
        case FanRole::Cpu:     return L"CPU";
        case FanRole::Gpu:     return L"GPU";
        case FanRole::Exhaust: return L"Exhaust";
        case FanRole::Pump:    return L"Pump";
        case FanRole::Intake:  return L"Intake";
        case FanRole::Vrm:     return L"VRM";
        default:               return L"Fan";
    }
}

const wchar_t* KeyboardLightingTypeName(KeyboardLightingType type) {
    switch (type) {
        case KeyboardLightingType::Normal:                  return L"None / Standard";
        case KeyboardLightingType::FourZoneWithNumpad:      return L"4-Zone RGB (Numpad)";
        case KeyboardLightingType::FourZoneWithoutNumpad:   return L"4-Zone RGB (TKL)";
        case KeyboardLightingType::RgbPerKey:               return L"Per-Key RGB (HID/MCU)";
        case KeyboardLightingType::OneZoneWithNumpad:       return L"1-Zone RGB (Numpad)";
        case KeyboardLightingType::OneZoneWithoutNumpad:    return L"1-Zone RGB (TKL)";
        case KeyboardLightingType::FourZoneMcuWithNumpad:   return L"4-Zone MCU RGB (Numpad)";
        case KeyboardLightingType::FourZoneMcuWithoutNumpad:return L"4-Zone MCU RGB (TKL)";
        case KeyboardLightingType::LegacyFourZone:          return L"4-Zone RGB (Legacy WMI)";
        default:                                            return L"Unknown";
    }
}

uint8_t ZoneCountForLightingType(KeyboardLightingType type) {
    switch (type) {
        case KeyboardLightingType::FourZoneWithNumpad:
        case KeyboardLightingType::FourZoneWithoutNumpad:
        case KeyboardLightingType::LegacyFourZone:
            return 4;
        case KeyboardLightingType::OneZoneWithNumpad:
        case KeyboardLightingType::OneZoneWithoutNumpad:
            return 1;
        default:
            return 0;
    }
}

const wchar_t* ZoneDisplayName(size_t index) {
    switch (index) {
        case 0: return L"Right / Numpad";
        case 1: return L"Center";
        case 2: return L"Left";
        case 3: return L"WASD";
        default: return L"Unknown";
    }
}

const wchar_t* UsbTypeCScenarioName(uint8_t code) {
    switch (code) {
        case 0:  return L"OK / Normal";
        case 1:  return L"USB-C Adapter OK (Charges in Sleep/Off)";
        case 7:  return L"Adapter Rejected (Power Mismatch)";
        case 9:  return L"Incompatible USB-C Cable";
        case 10: return L"Non-HP USB-C Adapter";
        case 13: return L"Port Over-Voltage";
        default: return L"Other";
    }
}

const wchar_t* SmartAdapterStatusName(SmartAdapterStatus status) {
    switch (status) {
        case SmartAdapterStatus::NotSupported:     return L"Standard";
        case SmartAdapterStatus::MeetsRequirement: return L"OK (Full Rating)";
        case SmartAdapterStatus::BelowRequirement: return L"Under-Wattage";
        case SmartAdapterStatus::BatteryPower:     return L"Battery";
        case SmartAdapterStatus::NotFunctioning:   return L"Fault / Not Functioning";
        case SmartAdapterStatus::ConnectedTypeC:   return L"USB-C PD";
        default:                                   return L"Unknown";
    }
}

bool IsIntelCpuName(const std::wstring& cpu_name) {
    return ToUpper(cpu_name).find(L"INTEL") != std::wstring::npos;
}

bool ParseHexColor(const std::wstring& text, RgbColor& out) {
    std::wstring s = text;
    if (!s.empty() && s[0] == L'#') {
        s.erase(0, 1);
    } else if (s.size() >= 2 && s[0] == L'0' && (s[1] == L'x' || s[1] == L'X')) {
        s.erase(0, 2);
    }
    if (s.size() != 6) {
        return false;
    }
    int n[6];
    for (size_t i = 0; i < 6; ++i) {
        n[i] = HexNibble(s[i]);
        if (n[i] < 0) return false;
    }
    out.r = static_cast<uint8_t>((n[0] << 4) | n[1]);
    out.g = static_cast<uint8_t>((n[2] << 4) | n[3]);
    out.b = static_cast<uint8_t>((n[4] << 4) | n[5]);
    return true;
}

std::wstring FormatHexColor(const RgbColor& c) {
    wchar_t buf[16];
    swprintf_s(buf, L"#%02X%02X%02X", c.r, c.g, c.b);
    return buf;
}

SystemDesignData DecodeSystemDesignData(const std::vector<uint8_t>& buf, const std::wstring& board_id) {
    SystemDesignData out{};
    if (buf.size() < 8) {
        return out;
    }
    out.valid = true;
    out.raw = buf;
    out.shipping_adapter_watts = static_cast<uint16_t>(buf[0] | (static_cast<uint16_t>(buf[1]) << 8));
    out.byte2_raw = buf[2];
    out.thermal_policy_version = (buf[3] >= 1 && !IsForcedV0Board(board_id))
                                     ? ThermalPolicyVersion::V1
                                     : ThermalPolicyVersion::V0;
    out.sw_fan_control_supported = (buf[4] & 0x01u) != 0;
    out.extreme_mode_supported = (buf[4] & 0x02u) != 0;
    out.extreme_mode_unlocked = (buf[4] & 0x04u) != 0;
    out.dt_bios_fan_control = (buf[4] & 0x08u) != 0;
    out.two_byte_power_limit_supported = (buf[4] & 0x10u) != 0;
    out.default_pl4_watts = buf[5];
    out.bios_defined_oc_supported = (buf[6] & 0x01u) != 0;
    out.gpu_support_mask = buf[7];
    if (buf.size() > 8) {
        out.default_concurrent_tdp = buf[8];
    }
    if (buf.size() > 9) {
        out.load_line_levels = buf[9] & 0x0Fu;
        out.default_load_line = static_cast<uint8_t>((buf[9] >> 4) & 0x0Fu);
    }
    if (buf.size() > 10) {
        out.sensor_mask = buf[10];
        out.use_board_sensor_as_ir = ((buf[10] & 0x01u) == 0) && ((buf[10] & 0x02u) != 0);
    }
    if (buf.size() > 11) {
        out.hotkey_fn_p_flag = (buf[11] & 0x01u) != 0;
        out.hotkey_fn_f1_flag = (buf[11] & 0x02u) != 0;
    }
    return out;
}

AdapterStatusInfo DecodeAdapterStatus(const std::vector<uint8_t>& buf) {
    AdapterStatusInfo out{};
    if (buf.size() < 4) return out;
    out.valid = true;
    out.status = (buf[0] <= 5) ? static_cast<SmartAdapterStatus>(buf[0]) : SmartAdapterStatus::Unknown;
    out.supports_barrel = (buf[1] & 0x80u) != 0;
    out.usbc_design_watts = static_cast<int>(buf[2]) * 5;
    out.adapter_watts = (buf[3] != 0xFFu) ? (static_cast<int>(buf[3]) * 5) : 0;

    // Matches HP PerformanceControlHelper.IsLowWattage (0x01 / 0x0F).
    if (out.status == SmartAdapterStatus::ConnectedTypeC) {
        out.low_wattage = (out.adapter_watts > 0 && out.adapter_watts < out.usbc_design_watts) ||
                          (out.supports_barrel && out.usbc_design_watts == 0);
    } else if (out.status == SmartAdapterStatus::BelowRequirement ||
               out.status == SmartAdapterStatus::NotFunctioning) {
        out.low_wattage = true;
    } else {
        out.low_wattage = false;
    }
    return out;
}

bool DecodeThermalThrottling(const std::vector<uint8_t>& buf) {
    // Verified from HP PowerControlBase.GetIsThermalThrottling (0x20008 / 0x35):
    // returns throttling flag in data[2] == 1 (NOT data[0]).
    return buf.size() >= 3 && buf[2] == 1u;
}

uint8_t EncodeThermalPolicyByte(ThermalProfile profile, ThermalPolicyVersion ver) {
    if (profile == ThermalProfile::Unleashed) {
        return 0x04u;  // L8 / Extreme / Unleashed policy (same on V0 and V1)
    }
    if (ver == ThermalPolicyVersion::V1) {
        // Matches HP PerformanceControlHelper.SetFanMode + PowerControlBase.CurrentMode:
        // Eco maps to L2 (0x30) + cTGP=0/PPAB=0, whereas Cool/Quiet maps to L4 (0x50).
        switch (profile) {
            case ThermalProfile::Balanced:
            case ThermalProfile::Eco:
                return 0x30u;  // L2: Default / Balanced / Eco policy
            case ThermalProfile::Performance:
                return 0x31u;  // L7: Performance policy
            case ThermalProfile::Cool:
            case ThermalProfile::Quiet:
                return 0x50u;  // L4: Cool / Quiet policy
            default:
                return 0x30u;
        }
    }
    // ThermalPolicyVersion::V0 (legacy OMEN / Victus)
    switch (profile) {
        case ThermalProfile::Balanced:
        case ThermalProfile::Eco:
            return 0x00u;
        case ThermalProfile::Performance:
            return 0x01u;
        case ThermalProfile::Cool:
            return 0x02u;
        case ThermalProfile::Quiet:
            return 0x03u;
        default:
            return 0x00u;
    }
}

FanTable ParseFanTable(const std::vector<uint8_t>& buf) {
    FanTable table{};
    if (buf.size() < 4) return table;
    uint8_t num_fans = buf[0];
    if (num_fans == 0 || num_fans > 6) return table;

    table.num_fans = num_fans;
    size_t tuple_len = static_cast<size_t>(num_fans) + 1;
    size_t pos = 2;
    while (pos + tuple_len <= buf.size()) {
        bool all_zero = true;
        for (size_t i = 0; i < tuple_len; ++i) {
            if (buf[pos + i] != 0) {
                all_zero = false;
                break;
            }
        }
        if (all_zero) break;

        bool fans_zero = true;
        for (size_t i = 0; i < num_fans; ++i) {
            if (buf[pos + i] != 0) {
                fans_zero = false;
                break;
            }
        }
        if (!fans_zero) {
            FanTableRow row{};
            row.fan_levels.assign(buf.begin() + static_cast<ptrdiff_t>(pos),
                                  buf.begin() + static_cast<ptrdiff_t>(pos + num_fans));
            row.acoustic_db = buf[pos + num_fans];
            table.rows.push_back(std::move(row));
        }
        pos += tuple_len;
    }
    std::stable_sort(table.rows.begin(), table.rows.end(),
                     [](const FanTableRow& a, const FanTableRow& b) {
                         return a.fan_levels[0] < b.fan_levels[0];
                     });
    return table;
}

std::vector<uint8_t> FanLevelsForCpuRpm(const FanTable& table, uint8_t cpu_level_100rpm) {
    if (!table.valid()) return {};
    if (cpu_level_100rpm == 0) {
        return std::vector<uint8_t>(table.num_fans, 0u);
    }

    // Matches HP SwFanControlTable.GetSameLevelFans(cpuFan):
    // find the highest row whose fan0 <= cpu_level, apply fan1 differential offset,
    // and use table row values directly for fan2+ on 3-fan notebooks.
    int matched = -1;
    for (int i = static_cast<int>(table.rows.size()) - 1; i >= 0; --i) {
        if (!table.rows[i].fan_levels.empty() && cpu_level_100rpm >= table.rows[i].fan_levels[0]) {
            matched = i;
            break;
        }
    }
    const FanTableRow& row = (matched >= 0) ? table.rows[static_cast<size_t>(matched)] : table.rows.front();

    std::vector<uint8_t> out;
    out.reserve(table.num_fans);
    out.push_back(std::min<uint8_t>(cpu_level_100rpm, 254));
    for (size_t i = 1; i < table.num_fans; ++i) {
        if (i >= row.fan_levels.size()) {
            out.push_back(0);
        } else if (row.fan_levels[i] == 0) {
            out.push_back(0);
        } else if (i == 1) {
            int diff = static_cast<int>(row.fan_levels[1]) - static_cast<int>(row.fan_levels[0]);
            int gpu_lvl = std::clamp<int>(static_cast<int>(cpu_level_100rpm) + diff, 0, 254);
            out.push_back(static_cast<uint8_t>(gpu_lvl));
        } else {
            out.push_back(row.fan_levels[i]);
        }
    }
    return out;
}

std::vector<uint8_t> FanLevelsForPercent(const FanTable& table, uint8_t percent) {
    if (!table.valid()) return {};
    uint8_t p = std::min<uint8_t>(percent, 100);
    // Matches HP PerformanceControlHelper.SetSwFanControlLevelManualSlider:
    // continuous 100-RPM range from MinRpm to MaxRpm, then differential GPU mapping.
    uint8_t min_lvl = table.MinFan0Level();
    uint8_t max_lvl = table.MaxFan0Level();
    if (max_lvl <= min_lvl) {
        return FanLevelsForCpuRpm(table, max_lvl);
    }
    int target_cpu = static_cast<int>(min_lvl) +
                     static_cast<int>(std::lround((static_cast<double>(p) / 100.0) *
                                                  static_cast<double>(max_lvl - min_lvl)));
    return FanLevelsForCpuRpm(table, static_cast<uint8_t>(std::clamp(target_cpu, 0, 254)));
}

std::vector<FanRole> DecodeFanRoles(
    const std::vector<uint8_t>& buf,
    bool* out_clean_creek,
    uint16_t* out_clean_creek_mask) {
    std::vector<FanRole> roles;
    if (buf.size() < 4) return roles;

    // Bytes 0..3 hold 4-bit nibbles for fan types (up to 7 fans, matching PerformanceControlHelper::GetFanType).
    // Preserve fixed slot indices for sparse desktop headers and trim only trailing Unsupported slots.
    roles.reserve(7);
    for (size_t i = 0; i < 4; ++i) {
        uint8_t lo = buf[i] & 0x0Fu;
        uint8_t hi = (buf[i] >> 4) & 0x0Fu;
        roles.push_back(static_cast<FanRole>(lo));
        if (i < 3) roles.push_back(static_cast<FanRole>(hi));
    }
    while (!roles.empty() && roles.back() == FanRole::Unsupported) {
        roles.pop_back();
    }
    uint16_t mask = 0;
    if (buf.size() >= 10) {
        mask = static_cast<uint16_t>(buf[8]) | (static_cast<uint16_t>(buf[9] & 0x3Fu) << 8);
    }
    if (out_clean_creek_mask) *out_clean_creek_mask = mask;
    if (out_clean_creek) *out_clean_creek = (mask != 0);
    return roles;
}

void SanitizeBiosPowerLimits(BiosPowerLimits& p, uint16_t max_psu_watts, bool two_byte_supported) {
    uint16_t cap_pl1 = 160;
    uint16_t cap_pl2 = 200;
    if (max_psu_watts >= 100) {
        cap_pl1 = std::min<uint16_t>(200, static_cast<uint16_t>(max_psu_watts - 30));
        cap_pl2 = std::min<uint16_t>(240, max_psu_watts);
    } else if (max_psu_watts > 0) {
        // Under-100W USB-C PD adapters (e.g. 65W/90W): cap tightly instead of widening to 160W/200W.
        cap_pl1 = std::max<uint16_t>(
            25, (max_psu_watts > 30) ? static_cast<uint16_t>(max_psu_watts - 30) : static_cast<uint16_t>(25));
        cap_pl2 = std::max<uint16_t>(35, std::max<uint16_t>(cap_pl1, max_psu_watts));
    }
    uint16_t cap_pl4 = two_byte_supported ? 300 : 254;

    p.pl1_watts = std::clamp<uint16_t>(p.pl1_watts, 15, cap_pl1);
    p.pl2_watts = std::clamp<uint16_t>(p.pl2_watts, std::max<uint16_t>(25, p.pl1_watts), cap_pl2);
    p.pl4_watts = std::clamp<uint16_t>(p.pl4_watts, std::max<uint16_t>(60, p.pl2_watts), cap_pl4);
    p.icc_max_amps = std::clamp<uint16_t>(p.icc_max_amps, 60, 240);
}

GpuPowerState GpuPowerForProfile(ThermalProfile profile) {
    // Matches HP AdaptivePowerControlV1.UpdateTgpPpab + GpuData.GPS_MAX (87 C / 0x57).
    switch (profile) {
        case ThermalProfile::Eco:
        case ThermalProfile::Cool:
        case ThermalProfile::Quiet:
            return {false, false, 1, 87};
        case ThermalProfile::Balanced:
            return {false, true, 1, 87};
        case ThermalProfile::Performance:
        case ThermalProfile::Unleashed:
            return {true, true, 1, 87};
        default:
            return {false, true, 1, 87};
    }
}

ProfilePowerTarget ProfilePowerDefaults(
    ThermalProfile profile,
    uint16_t max_psu_watts,
    bool two_byte_supported,
    uint8_t default_concurrent_tdp) {
    ProfilePowerTarget t{};
    if (max_psu_watts >= 270) {
        switch (profile) {
            case ThermalProfile::Eco:
            case ThermalProfile::Cool:
            case ThermalProfile::Quiet:       t = {35, 45, 0}; break;
            case ThermalProfile::Balanced:    t = {60, 85, 0}; break;
            case ThermalProfile::Performance: t = {70, 100, 80}; break;
            case ThermalProfile::Unleashed:   t = {100, 130, 85}; break;
            default:                          t = {60, 85, 0}; break;
        }
    } else if (max_psu_watts >= 190 || max_psu_watts == 0) {
        // Matches 200W-250W OMEN 16 class (e.g., HP 8E35: Balanced 55W, Perf 60W, Unleashed 80W, TPP 72W).
        switch (profile) {
            case ThermalProfile::Eco:
            case ThermalProfile::Cool:
            case ThermalProfile::Quiet:       t = {35, 45, 0}; break;
            case ThermalProfile::Balanced:    t = {55, 75, 0}; break;
            case ThermalProfile::Performance: t = {60, 85, 72}; break;
            case ThermalProfile::Unleashed:   t = {80, 105, 72}; break;
            default:                          t = {55, 75, 0}; break;
        }
    } else {
        // Compact 120W-180W Victus / Transcend 14 class.
        switch (profile) {
            case ThermalProfile::Eco:
            case ThermalProfile::Cool:
            case ThermalProfile::Quiet:       t = {25, 35, 0}; break;
            case ThermalProfile::Balanced:    t = {40, 55, 0}; break;
            case ThermalProfile::Performance: t = {48, 65, 55}; break;
            case ThermalProfile::Unleashed:   t = {60, 80, 60}; break;
            default:                          t = {40, 55, 0}; break;
        }
    }
    if (default_concurrent_tdp > 0 &&
        (profile == ThermalProfile::Performance || profile == ThermalProfile::Unleashed)) {
        // Respect SystemDesignData[8] (DefaultConcurrentTdp): never drop below BIOS baseline.
        if (t.concurrent_tdp < default_concurrent_tdp) {
            t.concurrent_tdp = default_concurrent_tdp;
        }
    }
    BiosPowerLimits lim{t.pl1_watts, t.pl2_watts, 140, 140};
    SanitizeBiosPowerLimits(lim, max_psu_watts, two_byte_supported);
    t.pl1_watts = lim.pl1_watts;
    t.pl2_watts = lim.pl2_watts;
    return t;
}

std::vector<uint8_t> EncodePowerLimits1Byte(uint8_t pl1_watts, uint8_t pl2_watts, bool is_intel) {
    // Verified from HP PowerControlBase.SetPowerLimit (0x20008 / 0x29):
    // byte[0] = PL2 (forced 0xFF on Intel platforms; on AMD defaults to pl1 when pl2==0),
    // byte[1] = PL1, byte[2] = 0xFF (skip PL4), byte[3] = 0xFF (skip concurrent TDP).
    uint8_t p1 = std::min<uint8_t>(pl1_watts, 254);
    uint8_t p2 = 0xFFu;
    if (!is_intel) {
        p2 = (pl2_watts == 0) ? p1 : std::min<uint8_t>(pl2_watts, 254);
    }
    return {p2, p1, 0xFFu, 0xFFu};
}

std::vector<uint8_t> EncodeConcurrentTdp1Byte(uint8_t tpp_watts) {
    // Verified from PowerControlBase.SetConcurrentTdp (0x20008 / 0x29):
    // byte[0..2] = 0xFF (leave PL2/PL1/PL4 unchanged), byte[3] = concurrent TDP (TPP) value.
    return {0xFFu, 0xFFu, 0xFFu, std::min<uint8_t>(tpp_watts, 254)};
}

std::vector<uint8_t> EncodePl41Byte(uint8_t pl4_watts) {
    return {0xFFu, 0xFFu, std::min<uint8_t>(pl4_watts, 254), 0xFFu};
}

std::vector<uint8_t> EncodePowerLimits2Byte(uint16_t pl1_watts, uint16_t pl2_watts) {
    // Verified from PowerControlBase.SetTwoBytePowerLimit (0x20008 / 0x37, 128 bytes):
    // [0]=0x20, [2..3]=0xFFFF (skip PL4), [6..7]=PL2 LE, [10..11]=PL1 LE.
    std::vector<uint8_t> buf(128, 0);
    buf[0] = 0x20u;
    buf[1] = 0x00u;
    buf[2] = 0xFFu;
    buf[3] = 0xFFu;
    buf[6] = static_cast<uint8_t>(pl2_watts & 0xFFu);
    buf[7] = static_cast<uint8_t>((pl2_watts >> 8) & 0xFFu);
    buf[10] = static_cast<uint8_t>(pl1_watts & 0xFFu);
    buf[11] = static_cast<uint8_t>((pl1_watts >> 8) & 0xFFu);
    return buf;
}

std::vector<uint8_t> EncodePl42Byte(uint16_t pl4_watts) {
    // Verified from PowerControlBase.SetPL4 (0x20008 / 0x37, 128 bytes):
    // [0]=0x20, [2..3]=PL4 LE, [6..7]=0xFFFF (skip PL2), [10..11]=0xFFFF (skip PL1).
    std::vector<uint8_t> buf(128, 0);
    buf[0] = 0x20u;
    buf[1] = 0x00u;
    buf[2] = static_cast<uint8_t>(pl4_watts & 0xFFu);
    buf[3] = static_cast<uint8_t>((pl4_watts >> 8) & 0xFFu);
    buf[6] = 0xFFu;
    buf[7] = 0xFFu;
    buf[10] = 0xFFu;
    buf[11] = 0xFFu;
    return buf;
}

std::vector<uint8_t> EncodeIccMaxPayload(uint16_t icc_amps) {
    // Verified from PerformanceControlHelper.SetIccMaxByWmi (0x20008 / 0x37, 128 bytes):
    // [0]=0x00, [1]=0x0F, [2..3]=icc_amps LE.
    std::vector<uint8_t> buf(128, 0);
    buf[0] = 0x00u;
    buf[1] = 0x0Fu;
    buf[2] = static_cast<uint8_t>(icc_amps & 0xFFu);
    buf[3] = static_cast<uint8_t>((icc_amps >> 8) & 0xFFu);
    return buf;
}

std::vector<uint8_t> EncodeLoadLinePayload(uint8_t level) {
    // Verified from PerformanceControlHelper.SetLoadLine (0x20008 / 0x37, 128 bytes):
    // [0]=0x00, [1]=0x0D, [2]=level (1..load_line_levels).
    std::vector<uint8_t> buf(128, 0);
    buf[0] = 0x00u;
    buf[1] = 0x0Du;
    buf[2] = level;
    return buf;
}

uint8_t DecodeLoadLineResponse(const std::vector<uint8_t>& buf) {
    return (buf.size() >= 3) ? buf[2] : 0u;
}

MemoryXmpInfo DecodeMemoryXmpInfo(const std::vector<uint8_t>& buf) {
    // Verified from DeviceLibSingletonModel.CheckMemoryOCByWMI & GetXMPMemorySpeedData (0x20008 / 0x18):
    // [0] = mode index, [2] == 1 => HP certified XMP, [3..] = big-endian uint16 speed entries in MHz.
    MemoryXmpInfo out{};
    if (buf.size() < 5) {
        return out;
    }
    out.mode_index = buf[0];
    out.hp_certified = (buf[2] == 1u);
    for (size_t i = 3; i + 1 < buf.size(); i += 2) {
        uint16_t mhz = static_cast<uint16_t>((static_cast<uint16_t>(buf[i]) << 8) | buf[i + 1]);
        if (mhz == 0) continue;
        if (mhz >= 800 && mhz <= 16000) {
            out.speeds_mhz.push_back(mhz);
        }
    }
    out.valid = out.hp_certified || !out.speeds_mhz.empty();
    return out;
}

std::vector<uint8_t> EncodeDesktopFanLevels(const std::vector<uint8_t>& levels_pct) {
    // Verified from PerformanceControlHelper.DtSetFanLevel & DynamicFanCurve.SetFanSpeeds (0x20008 / 0x32):
    // 128-byte payload; bytes[0..6] hold per-fan duty (0..100) or 0xFF to leave slot unchanged.
    std::vector<uint8_t> buf(128, 0);
    for (size_t i = 0; i < 7; ++i) {
        buf[i] = 0xFFu;
    }
    size_t n = std::min<size_t>(levels_pct.size(), 7);
    for (size_t i = 0; i < n; ++i) {
        uint8_t v = levels_pct[i];
        buf[i] = (v == 0xFFu) ? 0xFFu : std::min<uint8_t>(v, 100);
    }
    return buf;
}

std::vector<uint8_t> EncodeCleanCreekStartLevels(uint8_t fan_count, uint16_t cc_mask, uint8_t speed_100rpm) {
    // Verified from AdaptivePowerControlV1.ProcessCleanCreek:
    // bit 7 (0x80) requests reverse spin on supported fans; 0xFF leaves unsupported fans untouched.
    uint8_t n = std::clamp<uint8_t>(fan_count == 0 ? 2 : fan_count, 1, 4);
    uint8_t spd = std::clamp<uint8_t>(speed_100rpm, 15, 45);
    std::vector<uint8_t> lvls(n, 0xFFu);
    for (uint8_t i = 0; i < n; ++i) {
        if ((cc_mask & (1u << i)) != 0) {
            lvls[i] = static_cast<uint8_t>(0x80u | spd);
        }
    }
    return lvls;
}

std::vector<uint8_t> EncodeCleanCreekStopLevels(uint8_t fan_count, uint16_t cc_mask) {
    // Verified from AdaptivePowerControlV1.RestoreFanSpeedForCleanCreek:
    // 0x7F clears reverse mode on supported fans; 0xFF leaves unsupported fans untouched.
    uint8_t n = std::clamp<uint8_t>(fan_count == 0 ? 2 : fan_count, 1, 4);
    std::vector<uint8_t> lvls(n, 0xFFu);
    for (uint8_t i = 0; i < n; ++i) {
        if ((cc_mask & (1u << i)) != 0) {
            lvls[i] = 0x7Fu;
        }
    }
    return lvls;
}

bool CheckCleanCreekSafety(
    bool on_ac_power,
    int cpu_temp_c,
    int gpu_temp_c,
    int ir_temp_c,
    std::wstring& out_reason) {
    if (!on_ac_power) {
        out_reason = L"Plug in AC power before running CleanCreek reverse-fan cleaning.";
        return false;
    }
    if (cpu_temp_c < 0 && ir_temp_c < 0) {
        out_reason = L"CPU and chassis thermal sensors are unavailable (refusing blind reverse-fan spin).";
        return false;
    }
    if (cpu_temp_c >= 75) {
        out_reason = L"CPU temperature (" + std::to_wstring(cpu_temp_c) +
                     L"\u00B0C) is too warm (must be < 75\u00B0C).";
        return false;
    }
    if (gpu_temp_c >= 65) {
        out_reason = L"GPU temperature (" + std::to_wstring(gpu_temp_c) +
                     L"\u00B0C) is too warm (must be < 65\u00B0C).";
        return false;
    }
    if (ir_temp_c >= 55) {
        out_reason = L"Chassis IR sensor (" + std::to_wstring(ir_temp_c) +
                     L"\u00B0C) is too warm (must be < 55\u00B0C).";
        return false;
    }
    out_reason = L"Ready (AC connected, thermals cool)";
    return true;
}

bool DecodeFourZoneBuffer(const std::vector<uint8_t>& buf, FourZoneColors& out) {
    constexpr size_t kRequired = wmi_cmd::kFourZoneColorOffset + wmi_cmd::kFourZoneCount * 3;
    if (buf.size() < kRequired) {
        return false;
    }
    for (size_t i = 0; i < wmi_cmd::kFourZoneCount; ++i) {
        size_t off = wmi_cmd::kFourZoneColorOffset + i * 3;
        out.zones[i].r = buf[off + 0];
        out.zones[i].g = buf[off + 1];
        out.zones[i].b = buf[off + 2];
    }
    return true;
}

bool EncodeFourZoneBuffer(std::vector<uint8_t>& in_out_buf, const FourZoneColors& colors) {
    if (in_out_buf.size() < wmi_cmd::kFourZoneBufferSize) {
        in_out_buf.resize(wmi_cmd::kFourZoneBufferSize, 0);
    }
    for (size_t i = 0; i < wmi_cmd::kFourZoneCount; ++i) {
        size_t off = wmi_cmd::kFourZoneColorOffset + i * 3;
        in_out_buf[off + 0] = colors.zones[i].r;
        in_out_buf[off + 1] = colors.zones[i].g;
        in_out_buf[off + 2] = colors.zones[i].b;
    }
    return true;
}

uint8_t EncodeGpuModeByte(GpuMode mode, bool no_reboot_flag) {
    uint8_t raw = static_cast<uint8_t>(mode) & 0x7Fu;
    return no_reboot_flag ? static_cast<uint8_t>(raw | 0x80u) : raw;
}

GpuMode DecodeGpuModeByte(uint8_t raw_byte, bool* out_no_reboot_flag) {
    if (out_no_reboot_flag) {
        *out_no_reboot_flag = (raw_byte & 0x80u) != 0;
    }
    uint8_t mode_val = raw_byte & 0x7Fu;
    switch (mode_val) {
        case 0: return GpuMode::Hybrid;
        case 1: return GpuMode::Discrete;
        case 2: return GpuMode::Optimus;
        case 3: return GpuMode::Uma;
        default: return GpuMode::Unknown;
    }
}

uint8_t EncodeBrightnessByte(bool enabled, uint8_t brightness) {
    uint8_t clamped = std::min<uint8_t>(brightness, 100);
    if (enabled) {
        if (clamped == 0) clamped = 100;
        return static_cast<uint8_t>(0x80u | clamped);
    }
    return clamped;
}

BacklightState DecodeBrightnessByte(uint8_t raw_byte) {
    BacklightState st{};
    st.raw_byte = raw_byte;
    st.enabled = (raw_byte & 0x80u) != 0;
    st.brightness = std::min<uint8_t>(static_cast<uint8_t>(raw_byte & 0x7Fu), 100);
    return st;
}

void OmenHardware::ProbeCapabilities(
    OmenCapabilities& out,
    const std::wstring& board_id,
    bool is_desktop) {
    out = OmenCapabilities{};
    out.is_desktop = is_desktop;
    std::wstring err;

    // 1. SystemDesignData (0x20008 / 0x28)
    GetSystemDesignData(out.design, board_id, err);
    out.sw_fan_control_supported = out.design.sw_fan_control_supported;
    out.load_line_supported = (out.design.load_line_levels > 0 && out.design.default_load_line > 0);
    if (out.load_line_supported) {
        uint8_t ll = 0;
        if (GetLoadLine(ll, err) && ll > 0) {
            out.current_load_line = ll;
        } else {
            out.current_load_line = out.design.default_load_line;
        }
    }

    // 2. GPU Switcher (reuse SystemDesignData[7] to avoid duplicate 0x20008/0x28 call; legacy 0x01/0x52 fallback)
    if (out.design.valid && out.design.gpu_support_mask != 0) {
        out.gpu_support_mask = out.design.gpu_support_mask;
        out.gpu_switcher_legacy = false;
        out.gpu_switcher_supported = true;
    } else if (GetSupportedGpuModes(out.gpu_support_mask, out.gpu_switcher_legacy, err)) {
        out.gpu_switcher_supported = (out.gpu_support_mask != 0);
    }

    // 3. Fans (count, roles, table, max fan, desktop per-fan)
    bool ocp = false, otp = false;
    GetFanCountAndProtection(out.fan_count, ocp, otp, err);
    GetFanRoles(out.fan_roles, out.clean_creek_supported, err, &out.clean_creek_fan_mask);
    if (!out.clean_creek_supported) {
        IsLegacyCleanCreekSupported(out.legacy_clean_creek_supported, err);
    }
    if (GetFanTable(out.fan_table, err) && out.fan_table.valid()) {
        if (out.fan_count == 0) out.fan_count = out.fan_table.num_fans;
        if (!out.design.valid && !out.is_desktop) {
            out.sw_fan_control_supported = true;
        }
    }
    out.desktop_sw_fan_supported =
        out.is_desktop && !out.design.dt_bios_fan_control && !out.fan_roles.empty();
    bool max_fan_val = false;
    out.max_fan_supported = GetMaxFan(max_fan_val, err);

    // 4. BIOS Memory XMP Info (0x20008 / 0x18, read-only)
    GetMemoryXmpInfo(out.memory_xmp, err);

    // 5. GPU Power Control (cTGP / PPAB)
    GpuPowerState gp{};
    out.gpu_power_supported = GetGpuPower(gp, err);

    // 5. Keyboard Lighting (0x20008/0x2B + legacy 0x20009/0x01 fallback)
    if (GetKeyboardLightingType(out.kb_type, err)) {
        out.wmi_rgb_zone_count = ZoneCountForLightingType(out.kb_type);
    }
    BacklightState bl{};
    out.wmi_backlight_supported = GetBacklight(bl, err);
    if (out.wmi_rgb_zone_count == 0 && out.wmi_backlight_supported) {
        // Fallback probe: if GetFourZoneColors succeeds on an older OMEN/Victus, expose 4-zone WMI.
        FourZoneColors test_colors{};
        if (GetFourZoneColors(test_colors, err)) {
            out.wmi_rgb_zone_count = 4;
            if (out.kb_type == KeyboardLightingType::Unknown) {
                out.kb_type = KeyboardLightingType::LegacyFourZone;
            }
        }
    }
}

bool OmenHardware::GetSystemDesignData(
    SystemDesignData& out,
    const std::wstring& board_id,
    std::wstring& err) {
    out = SystemDesignData{};
    std::vector<uint8_t> zeros(4, 0);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeSystemDesignData, zeros, 128);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    out = DecodeSystemDesignData(res.data, board_id);
    if (!out.valid) {
        err = L"SystemDesignData payload too short.";
        return false;
    }
    return true;
}

bool OmenHardware::GetSupportedGpuModes(uint8_t& out_mask, bool& out_legacy, std::wstring& err) {
    out_mask = kGpuSupportNone;
    out_legacy = false;

    std::vector<uint8_t> zeros(4, 0);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeSystemDesignData, zeros, 128);
    if (res.ok() && res.data.size() > 7 && res.data[7] != 0) {
        out_mask = res.data[7];
        return true;
    }

    if (SUCCEEDED(res.hresult)) {
        WmiBiosResult legacy = bios_.Execute(
            wmi_cmd::kBiosConfigRead, wmi_cmd::kTypeGpuMode, {}, 4);
        if (legacy.ok()) {
            out_legacy = true;
            out_mask = static_cast<uint8_t>(kGpuSupportHybrid | kGpuSupportDiscrete);
            return true;
        }
        err = legacy.error_message;
        return false;
    }

    err = res.error_message;
    return false;
}

bool OmenHardware::GetGpuMode(GpuMode& out_mode, bool& out_no_reboot_flag, std::wstring& err) {
    out_mode = GpuMode::Unknown;
    out_no_reboot_flag = false;

    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kBiosConfigRead, wmi_cmd::kTypeGpuMode, {}, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    if (res.data.empty()) {
        err = L"BIOS returned empty GPU mode payload.";
        return false;
    }
    out_mode = DecodeGpuModeByte(res.data[0], &out_no_reboot_flag);
    return true;
}

bool OmenHardware::SetGpuMode(GpuMode mode, bool force, bool no_reboot_flag, std::wstring& err) {
    if (mode == GpuMode::Unknown) {
        err = L"Invalid GPU mode.";
        return false;
    }

    if (!force) {
        uint8_t mask = 0;
        bool legacy = false;
        std::wstring cap_err;
        if (GetSupportedGpuModes(mask, legacy, cap_err) && mask != 0) {
            if (!IsGpuModeSupported(mask, mode)) {
                err = L"Mode '" + std::wstring(GpuModeName(mode)) +
                      L"' is not reported as supported by BIOS (supported: " +
                      FormatGpuSupportMask(mask) + L"). Use --force to override.";
                return false;
            }
        }
    }

    std::vector<uint8_t> payload(4, 0);
    payload[0] = EncodeGpuModeByte(mode, no_reboot_flag);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kBiosConfigWrite, wmi_cmd::kTypeGpuMode, payload, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    return true;
}

bool OmenHardware::SetThermalProfile(
    ThermalProfile profile,
    ThermalPolicyVersion ver,
    bool fan_control_by_bios,
    std::wstring& err) {
    uint8_t policy_byte = EncodeThermalPolicyByte(profile, ver);
    return SetThermalPolicyRaw(policy_byte, fan_control_by_bios, err);
}

bool OmenHardware::SetThermalPolicyRaw(
    uint8_t policy_byte,
    bool fan_control_by_bios,
    std::wstring& err) {
    std::vector<uint8_t> payload = {
        0xFFu,
        policy_byte,
        static_cast<uint8_t>(fan_control_by_bios ? 1u : 0u),
        0x00u,
    };
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeSetThermalPolicy, payload, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    return true;
}

bool OmenHardware::GetFanCountAndProtection(
    uint8_t& out_fans,
    bool& out_ocp,
    bool& out_otp,
    std::wstring& err) {
    out_fans = 0;
    out_ocp = false;
    out_otp = false;
    std::vector<uint8_t> zeros(4, 0);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeNumOfFans, zeros, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    if (!res.data.empty()) {
        out_fans = res.data[0];
    }
    if (res.data.size() >= 2) {
        out_ocp = (res.data[1] & 0x01u) != 0;
        out_otp = (res.data[1] & 0x02u) != 0;
    }
    return true;
}

bool OmenHardware::SendHeartbeat(bool& out_ocp, bool& out_otp, std::wstring& err) {
    uint8_t fans = 0;
    return GetFanCountAndProtection(fans, out_ocp, out_otp, err);
}

bool OmenHardware::GetFanRoles(
    std::vector<FanRole>& out_roles,
    bool& out_clean_creek,
    std::wstring& err,
    uint16_t* out_clean_creek_mask) {
    out_roles.clear();
    out_clean_creek = false;
    if (out_clean_creek_mask) *out_clean_creek_mask = 0;
    std::vector<uint8_t> zeros(4, 0);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeGetFanType, zeros, 128);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    out_roles = DecodeFanRoles(res.data, &out_clean_creek, out_clean_creek_mask);
    return !out_roles.empty();
}

bool OmenHardware::GetFanTable(FanTable& out_table, std::wstring& err) {
    out_table = FanTable{};
    std::vector<uint8_t> zeros(4, 0);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeGetFanTable, zeros, 128);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    out_table = ParseFanTable(res.data);
    if (!out_table.valid()) {
        err = L"BIOS returned empty or invalid fan table.";
        return false;
    }
    return true;
}

bool OmenHardware::GetFanSpeeds(
    std::vector<uint32_t>& out_rpms,
    std::wstring& err,
    uint8_t expected_fan_count) {
    out_rpms.clear();
    std::vector<uint8_t> zeros(4, 0);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeGetFanLevel, zeros, 128);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    if (expected_fan_count > 0) {
        size_t n = std::min<size_t>(expected_fan_count, res.data.size());
        out_rpms.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            out_rpms.push_back(static_cast<uint32_t>(res.data[i]) * 100u);
        }
        return true;
    }
    // Fallback when fan count is unknown: scan up to 6 slots and trim trailing zeros
    // so a stopped fan 0 (0 RPM idle) does not hide spinning fan 1+.
    size_t scan = std::min<size_t>(res.data.size(), 6);
    size_t last_nz = 0;
    for (size_t i = 0; i < scan; ++i) {
        if (res.data[i] != 0) last_nz = i + 1;
    }
    out_rpms.reserve(last_nz);
    for (size_t i = 0; i < last_nz; ++i) {
        out_rpms.push_back(static_cast<uint32_t>(res.data[i]) * 100u);
    }
    return true;
}

bool OmenHardware::GetMaxFan(bool& out_on, std::wstring& err) {
    out_on = false;
    std::vector<uint8_t> zeros(4, 0);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeGetMaxFan, zeros, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    if (!res.data.empty()) {
        out_on = (res.data[0] != 0);
    }
    return true;
}

bool OmenHardware::SetMaxFan(bool on, std::wstring& err) {
    std::vector<uint8_t> payload(4, 0);
    payload[0] = on ? 1u : 0u;
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeSetMaxFan, payload, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    return true;
}

bool OmenHardware::EnterSoftwareFanControl(
    ThermalProfile profile,
    ThermalPolicyVersion ver,
    std::wstring& err) {
    // Verified from HP Entry.ApplySettings / PowerControlBase.IsNBBiosFanControl:
    // Max Fan must be cleared and 0x20008/0x1A sent with fanControlByBios = 0 before
    // driving 0x20008/0x2E, otherwise the EC BIOS fan loop fights or overrides manual levels.
    std::wstring max_err;
    SetMaxFan(false, max_err);
    return SetThermalProfile(profile, ver, false, err);
}

bool OmenHardware::SetFanLevels(const std::vector<uint8_t>& levels_100rpm, std::wstring& err) {
    if (levels_100rpm.empty()) {
        err = L"No fan speed levels specified.";
        return false;
    }
    std::vector<uint8_t> payload(128, 0);
    size_t count = std::min<size_t>(levels_100rpm.size(), 4);
    for (size_t i = 0; i < count; ++i) {
        payload[i] = levels_100rpm[i];
    }
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeSetFanLevel, payload, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    return true;
}

bool OmenHardware::SetFanPercent(uint8_t percent, const FanTable& table, std::wstring& err) {
    if (!table.valid()) {
        err = L"BIOS fan table unavailable on this device.";
        return false;
    }
    // Disable Max Fan first so BIOS accepts manual speed levels cleanly.
    std::wstring max_err;
    SetMaxFan(false, max_err);

    std::vector<uint8_t> levels = FanLevelsForPercent(table, percent);
    return SetFanLevels(levels, err);
}

bool OmenHardware::SetFanPercent(
    uint8_t percent,
    const FanTable& table,
    ThermalProfile profile,
    ThermalPolicyVersion ver,
    std::wstring& err) {
    if (!table.valid()) {
        err = L"BIOS fan table unavailable on this device.";
        return false;
    }
    std::wstring handoff_err;
    EnterSoftwareFanControl(profile, ver, handoff_err);
    std::vector<uint8_t> levels = FanLevelsForPercent(table, percent);
    return SetFanLevels(levels, err);
}

bool OmenHardware::SetFanAuto(ThermalProfile profile, ThermalPolicyVersion ver, std::wstring& err) {
    std::wstring max_err;
    SetMaxFan(false, max_err);
    // Reset manual fan speed to 0 and hand control back to BIOS thermal policy.
    // If SetThermalProfile fails, retry once and restore a safe non-zero fallback so fans
    // can never remain stranded at 0 RPM.
    std::wstring rst_err;
    bool cleared_levels = SetFanLevels({0, 0}, rst_err);
    if (!SetThermalProfile(profile, ver, true, err)) {
        std::wstring retry_err;
        if (SetThermalProfile(profile, ver, true, retry_err)) {
            err.clear();
            return true;
        }
        if (cleared_levels) {
            std::wstring fb_err;
            SetFanLevels({30, 30}, fb_err);
        }
        return false;
    }
    return true;
}

bool OmenHardware::GetDesktopFanLevels(std::vector<uint8_t>& out_levels, std::wstring& err) {
    out_levels.clear();
    std::vector<uint8_t> zeros(4, 0);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeGetFanLevel, zeros, 128);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    size_t n = std::min<size_t>(7, res.data.size());
    out_levels.assign(res.data.begin(), res.data.begin() + static_cast<ptrdiff_t>(n));
    return !out_levels.empty();
}

bool OmenHardware::SetDesktopFanLevels(const std::vector<uint8_t>& levels_pct, std::wstring& err) {
    if (levels_pct.empty()) {
        err = L"No desktop fan levels specified.";
        return false;
    }
    std::vector<uint8_t> payload = EncodeDesktopFanLevels(levels_pct);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeDtSetFanLevel, payload, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    return true;
}

bool OmenHardware::IsLegacyCleanCreekSupported(bool& out_supported, std::wstring& err) {
    out_supported = false;
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kBiosConfigRead, wmi_cmd::kTypeLegacyCleanCreek, {}, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    if (!res.data.empty()) {
        out_supported = (res.data[0] & 0x20u) != 0;
    }
    return true;
}

bool OmenHardware::TriggerLegacyCleanCreek(std::wstring& err) {
    WmiBiosResult cur = bios_.Execute(
        wmi_cmd::kBiosConfigRead, wmi_cmd::kTypeLegacyCleanCreek, {}, 4);
    if (!cur.ok() || cur.data.size() < 4) {
        err = cur.ok() ? L"Legacy CleanCreek payload too short." : cur.error_message;
        return false;
    }
    std::vector<uint8_t> payload(cur.data.begin(), cur.data.begin() + 4);
    // Verified from PerformanceControlHelper.TriggerLegacyCleanCreek:
    // set bit 1 (0x02) for immediate trigger and clear bit 7 (0x7F).
    payload[3] = static_cast<uint8_t>((payload[3] | 0x02u) & 0x7Fu);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kBiosConfigWrite, wmi_cmd::kTypeLegacyCleanCreek, payload, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    return true;
}

bool OmenHardware::StartModernCleanCreek(
    uint8_t fan_count,
    uint16_t cc_mask,
    uint8_t speed_100rpm,
    std::wstring& err) {
    if (cc_mask == 0) {
        err = L"No reverse-capable fans reported by BIOS.";
        return false;
    }
    std::wstring max_err;
    SetMaxFan(false, max_err);
    std::vector<uint8_t> lvls = EncodeCleanCreekStartLevels(fan_count, cc_mask, speed_100rpm);
    return SetFanLevels(lvls, err);
}

bool OmenHardware::StopModernCleanCreek(
    uint8_t fan_count,
    uint16_t cc_mask,
    ThermalProfile profile,
    ThermalPolicyVersion ver,
    std::wstring& err) {
    if (cc_mask != 0) {
        std::wstring stop_err;
        std::vector<uint8_t> lvls = EncodeCleanCreekStopLevels(fan_count, cc_mask);
        SetFanLevels(lvls, stop_err);
    }
    return SetFanAuto(profile, ver, err);
}

bool OmenHardware::SetCpuPowerLimits(
    uint16_t pl1_watts,
    uint16_t pl2_watts,
    bool use_two_byte,
    std::wstring& err,
    bool is_intel) {
    if (use_two_byte) {
        std::vector<uint8_t> payload = EncodePowerLimits2Byte(pl1_watts, pl2_watts);
        WmiBiosResult res = bios_.Execute(
            wmi_cmd::kGamingControl, wmi_cmd::kTypeSetPowerLimitExt, payload, 4);
        if (!res.ok()) {
            err = res.error_message;
            return false;
        }
        return true;
    }
    std::vector<uint8_t> payload = EncodePowerLimits1Byte(
        static_cast<uint8_t>(std::min<uint16_t>(pl1_watts, 254)),
        static_cast<uint8_t>(std::min<uint16_t>(pl2_watts, 254)),
        is_intel);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeSetPowerLimit, payload, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    return true;
}

bool OmenHardware::SetConcurrentTdp(uint8_t tpp_watts, std::wstring& err) {
    if (tpp_watts == 0) return true;
    std::vector<uint8_t> payload = EncodeConcurrentTdp1Byte(tpp_watts);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeSetPowerLimit, payload, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    return true;
}

bool OmenHardware::SetCpuPl4(uint16_t pl4_watts, bool use_two_byte, std::wstring& err) {
    if (use_two_byte) {
        std::vector<uint8_t> payload = EncodePl42Byte(pl4_watts);
        WmiBiosResult res = bios_.Execute(
            wmi_cmd::kGamingControl, wmi_cmd::kTypeSetPowerLimitExt, payload, 4);
        if (!res.ok()) {
            err = res.error_message;
            return false;
        }
        return true;
    }
    std::vector<uint8_t> payload = EncodePl41Byte(
        static_cast<uint8_t>(std::min<uint16_t>(pl4_watts, 254)));
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeSetPowerLimit, payload, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    return true;
}

bool OmenHardware::SetCpuIccMax(uint16_t icc_amps, std::wstring& err) {
    std::vector<uint8_t> payload = EncodeIccMaxPayload(icc_amps);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeSetPowerLimitExt, payload, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    return true;
}

bool OmenHardware::GetLoadLine(uint8_t& out_level, std::wstring& err) {
    out_level = 0;
    std::vector<uint8_t> payload = {0x00u, 0x0Du, 0x00u, 0x00u};
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeGetPowerLimitExt, payload, 128);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    out_level = DecodeLoadLineResponse(res.data);
    return true;
}

bool OmenHardware::SetLoadLine(uint8_t level, uint8_t max_levels, std::wstring& err) {
    if (level == 0 || (max_levels > 0 && level > max_levels)) {
        err = L"Load-Line Calibration level out of supported range.";
        return false;
    }
    std::vector<uint8_t> payload = EncodeLoadLinePayload(level);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeSetPowerLimitExt, payload, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    return true;
}

bool OmenHardware::GetMemoryXmpInfo(MemoryXmpInfo& out_info, std::wstring& err) {
    out_info = MemoryXmpInfo{};
    std::vector<uint8_t> payload = {0x00u};
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeGetMemoryOc, payload, 128);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    out_info = DecodeMemoryXmpInfo(res.data);
    return out_info.valid;
}

bool OmenHardware::GetGpuPower(GpuPowerState& out_state, std::wstring& err) {
    out_state = GpuPowerState{};
    std::vector<uint8_t> zeros(4, 0);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeGetGpuPower, zeros, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    if (res.data.size() < 4) {
        err = L"BIOS returned truncated GPU power payload.";
        return false;
    }
    out_state.ctgp = (res.data[0] != 0);
    out_state.ppab = (res.data[1] != 0);
    out_state.dstate = res.data[2];
    out_state.gps = res.data[3];
    return true;
}

bool OmenHardware::SetGpuPower(const GpuPowerState& state, std::wstring& err) {
    std::vector<uint8_t> payload = {
        static_cast<uint8_t>(state.ctgp ? 1u : 0u),
        static_cast<uint8_t>(state.ppab ? 1u : 0u),
        state.dstate,
        state.gps,
    };
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeSetGpuPower, payload, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    return true;
}

BiosSensors OmenHardware::GetBiosSensors(uint8_t sensor_mask) {
    BiosSensors s{};
    // sensor_mask == 0 means older BIOS without SystemDesignData[10]; probe all 5 sensors.
    const uint8_t mask = (sensor_mask == 0) ? 0x1Fu : sensor_mask;
    auto read_sensor = [&](uint8_t id) -> int {
        if ((mask & (1u << id)) == 0) return -1;
        std::vector<uint8_t> in = {id, 0, 0, 0};
        WmiBiosResult res = bios_.Execute(
            wmi_cmd::kGamingControl, wmi_cmd::kTypeGetBiosSensor, in, 4);
        if (res.ok() && !res.data.empty()) {
            int val = static_cast<int>(res.data[0]);
            if (val > 0 && val < 130) {
                return val;
            }
        }
        return -1;
    };
    s.ir_temp_c = read_sensor(0);
    s.ambient_temp_c = read_sensor(1);
    s.pch_temp_c = read_sensor(2);
    s.vrm_temp_c = read_sensor(3);
    s.nb_ambient_temp_c = read_sensor(4);
    return s;
}

bool OmenHardware::GetAdapterStatus(AdapterStatusInfo& out_info, std::wstring& err) {
    out_info = AdapterStatusInfo{};
    WmiBiosResult adp = bios_.Execute(
        wmi_cmd::kBiosConfigRead, wmi_cmd::kTypeAdapterStatus, {}, 4);
    if (!adp.ok()) {
        err = adp.error_message;
        return false;
    }
    if (adp.data.size() < 4) {
        err = L"BIOS returned truncated adapter status payload.";
        return false;
    }
    out_info = DecodeAdapterStatus(adp.data);
    return out_info.valid;
}

bool OmenHardware::GetThermalThrottling(bool& out_throttling, std::wstring& err) {
    out_throttling = false;
    std::vector<uint8_t> thr_in = {0, 4, 0, 0};
    WmiBiosResult thr = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeGetThrottling, thr_in, 128);
    if (!thr.ok()) {
        err = thr.error_message;
        return false;
    }
    if (thr.data.size() < 3) {
        err = L"BIOS returned truncated thermal throttling payload.";
        return false;
    }
    out_throttling = DecodeThermalThrottling(thr.data);
    return true;
}

PowerDiagnostics OmenHardware::GetPowerDiagnostics() {
    PowerDiagnostics p{};
    std::wstring err;

    // Smart AC Adapter status & wattage (0x01 / 0x0F -> bytes[0..3])
    AdapterStatusInfo ai{};
    if (GetAdapterStatus(ai, err) &&
        (ai.adapter_watts > 0 || ai.status != SmartAdapterStatus::NotSupported)) {
        p.has_adapter = (ai.adapter_watts > 0);
        p.adapter_watts = ai.adapter_watts;
        p.adapter_status = ai.status;
        p.low_wattage_adapter = ai.low_wattage;
    }

    // USB Type-C scenario (0x2000B / 0x01)
    std::vector<uint8_t> z4(4, 0);
    WmiBiosResult usbc = bios_.Execute(
        wmi_cmd::kUsbTypeCControl, wmi_cmd::kTypeUsbTypeCStatus, z4, 128);
    if (usbc.ok() && !usbc.data.empty()) {
        p.has_usbc = true;
        p.usbc_scenario = usbc.data[0];
    }

    // PL4 & Concurrent TDP (0x20008 / 0x2A)
    WmiBiosResult pd = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeGetPowerData, {}, 128);
    if (pd.ok() && pd.data.size() >= 8) {
        p.has_power_data = true;
        p.pl4_watts = pd.data[6];
        p.concurrent_tdp = pd.data[7];
    }

    // OCP/OTP protection flags (0x20008 / 0x10)
    uint8_t fans = 0;
    if (GetFanCountAndProtection(fans, p.ocp_active, p.otp_active, err)) {
        p.has_protection = true;
    }

    // Thermal throttling flag (0x20008 / 0x35, in={0, 4, 0, 0} -> data[2] == 1)
    bool thr = false;
    if (GetThermalThrottling(thr, err)) {
        p.has_throttling = true;
        p.thermal_throttling = thr;
    }

    return p;
}

bool OmenHardware::GetKeyboardLightingType(KeyboardLightingType& out, std::wstring& err) {
    out = KeyboardLightingType::Unknown;
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeKeyboardType, {}, 4);
    if (res.ok() && !res.data.empty()) {
        uint8_t v = res.data[0];
        if (v <= 7) {
            out = static_cast<KeyboardLightingType>(v);
            return true;
        }
    }

    // Legacy fallback (2018-2020 OMEN/Victus): 0x20009 / Type 1 -> data[0] & 1
    WmiBiosResult legacy = bios_.Execute(
        wmi_cmd::kLedControl, wmi_cmd::kTypeLedIsSupported, {}, 128);
    if (legacy.ok() && !legacy.data.empty() && (legacy.data[0] & 0x01u) != 0) {
        out = KeyboardLightingType::LegacyFourZone;
        return true;
    }

    err = res.error_message.empty() ? legacy.error_message : res.error_message;
    return false;
}

bool OmenHardware::GetFourZoneColors(FourZoneColors& out_colors, std::wstring& err) {
    std::vector<uint8_t> in_buf(4, 0);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kLedControl, wmi_cmd::kTypeLedGetColor, in_buf, 128);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    if (!DecodeFourZoneBuffer(res.data, out_colors)) {
        err = L"BIOS returned truncated keyboard RGB buffer.";
        return false;
    }
    return true;
}

bool OmenHardware::ReadRawFourZoneBuffer(std::vector<uint8_t>& out_buf, std::wstring& err) {
    std::vector<uint8_t> in_buf(4, 0);
    WmiBiosResult cur = bios_.Execute(
        wmi_cmd::kLedControl, wmi_cmd::kTypeLedGetColor, in_buf, 128);
    if (!cur.ok()) {
        err = L"Failed to read 4-zone buffer: " + cur.error_message;
        return false;
    }
    out_buf = std::move(cur.data);
    if (out_buf.size() < wmi_cmd::kFourZoneBufferSize) {
        out_buf.resize(wmi_cmd::kFourZoneBufferSize, 0);
    }
    return true;
}

bool OmenHardware::WriteFourZoneColorsCached(
    std::vector<uint8_t>& cached_buf,
    const FourZoneColors& colors,
    std::wstring& err) {
    if (cached_buf.size() < wmi_cmd::kFourZoneBufferSize) {
        if (!ReadRawFourZoneBuffer(cached_buf, err)) return false;
    }
    EncodeFourZoneBuffer(cached_buf, colors);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kLedControl, wmi_cmd::kTypeLedSetColor, cached_buf, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    return true;
}

bool OmenHardware::SetFourZoneColors(const FourZoneColors& colors, std::wstring& err) {
    std::vector<uint8_t> write_buf;
    if (!ReadRawFourZoneBuffer(write_buf, err)) {
        return false;
    }
    return WriteFourZoneColorsCached(write_buf, colors, err);
}

bool OmenHardware::GetBacklight(BacklightState& out_state, std::wstring& err) {
    std::vector<uint8_t> in_buf(4, 0);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kLedControl, wmi_cmd::kTypeLedGetBrightness, in_buf, 128);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    if (res.data.empty()) {
        err = L"BIOS returned empty brightness payload.";
        return false;
    }
    out_state = DecodeBrightnessByte(res.data[0]);
    return true;
}

bool OmenHardware::SetBacklight(bool enabled, uint8_t brightness, std::wstring& err) {
    std::vector<uint8_t> payload(4, 0);
    payload[0] = EncodeBrightnessByte(enabled, brightness);
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kLedControl, wmi_cmd::kTypeLedSetBrightness, payload, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    return true;
}

bool OmenHardware::SetIdleBacklight(bool enabled, std::wstring& err) {
    std::vector<uint8_t> payload(4, 0);
    payload[0] = enabled ? 1u : 0u;
    WmiBiosResult res = bios_.Execute(
        wmi_cmd::kGamingControl, wmi_cmd::kTypeSetIdleBacklight, payload, 4);
    if (!res.ok()) {
        err = res.error_message;
        return false;
    }
    return true;
}

}  // namespace badomen
