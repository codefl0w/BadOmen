#pragma once

#include "wmi_bios.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace badomen {

// HP OMEN / Victus BIOS WMI command constants verified from OMEN Gaming Hub (1101.2612.3.0).
namespace wmi_cmd {
constexpr uint32_t kBiosConfigRead = 0x00000001u;
constexpr uint32_t kBiosConfigWrite = 0x00000002u;
constexpr uint32_t kGamingControl = 0x00020008u;
constexpr uint32_t kLedControl = 0x00020009u;
constexpr uint32_t kUsbTypeCControl = 0x0002000Bu;

// kBiosConfigRead / kBiosConfigWrite CommandTypes
constexpr uint32_t kTypeAdapterStatus = 0x0Fu;       // 15: byte[3] * 5 = AC adapter wattage
constexpr uint32_t kTypeLegacyCleanCreek = 0x2Cu;    // 44: legacy reverse-fan dust cleaning
constexpr uint32_t kTypeGpuMode = 0x52u;             // 82: Read/Write BIOS GPU MUX mode

// kGamingControl (0x20008) CommandTypes
constexpr uint32_t kTypeLightBarSupport = 0x01u;     // 1: chassis/lightbar support
constexpr uint32_t kTypeNumOfFans = 0x10u;           // 16: byte[0]=fan count, byte[1]=OCP/OTP flags
constexpr uint32_t kTypeGetMemoryOc = 0x18u;         // 24: BIOS Memory XMP info (mode, HP certified, speeds)
constexpr uint32_t kTypeSetThermalPolicy = 0x1Au;    // 26: {0xFF, policy, fanControlByBios, 0}
constexpr uint32_t kTypeGetGpuPower = 0x21u;         // 33: {cTGP, ppab, dState, gps}
constexpr uint32_t kTypeSetGpuPower = 0x22u;         // 34: {cTGP, ppab, dState, gps}
constexpr uint32_t kTypeGetBiosSensor = 0x23u;       // 35: in[0]=sensorId (0..4) -> out[0]=temp C
constexpr uint32_t kTypeGetMaxFan = 0x26u;           // 38: out[0]=0(Off)/1(On)
constexpr uint32_t kTypeSetMaxFan = 0x27u;           // 39: in[0]=0(Off)/1(On)
constexpr uint32_t kTypeSystemDesignData = 0x28u;    // 40: 128-byte BIOS capability descriptor
constexpr uint32_t kTypeSetPowerLimit = 0x29u;       // 41: 4-byte {pl2, pl1, pl4, concurrentTdp} (0xFF=skip)
constexpr uint32_t kTypeGetPowerData = 0x2Au;        // 42: out[6]=PL4, out[7]=concurrentTdp
constexpr uint32_t kTypeKeyboardType = 0x2Bu;        // 43: out[0]=NbKeyboardLightingType (0..7)
constexpr uint32_t kTypeGetFanType = 0x2Cu;          // 44: nibbles=FanType, bytes 8..9=CleanCreek bits
constexpr uint32_t kTypeGetFanLevel = 0x2Du;         // 45: out[i] * 100 = live fan i RPM (or desktop duty)
constexpr uint32_t kTypeSetFanLevel = 0x2Eu;         // 46: 128-byte {fan1, fan2, [fan3], 0...}
constexpr uint32_t kTypeGetFanTable = 0x2Fu;         // 47: 128-byte BIOS fan RPM/dB step table
constexpr uint32_t kTypeSetIdleBacklight = 0x31u;    // 49: in[0]=0/1 backlight idle control
constexpr uint32_t kTypeDtSetFanLevel = 0x32u;       // 50: 128-byte 7-slot desktop fan duties (0..100, 0xFF=skip)
constexpr uint32_t kTypeGetThrottling = 0x35u;       // 53: in={0,4,0,0} -> out[2]==1 thermal throttling
constexpr uint32_t kTypeGetPowerLimitExt = 0x36u;    // 54: in={0,0x0D,0,0} -> out[2]=CPU Load-Line level
constexpr uint32_t kTypeSetPowerLimitExt = 0x37u;    // 55: 128-byte 2-byte PL1/PL2/PL4, LLC (0x0D), IccMax (0x0F)

// kLedControl (0x20009) CommandTypes
constexpr uint32_t kTypeLedIsSupported = 0x01u;      // 1: legacy OMEN lighting support probe
constexpr uint32_t kTypeLedGetColor = 0x02u;         // 2: 128-byte zone color buffer
constexpr uint32_t kTypeLedSetColor = 0x03u;         // 3: 128-byte zone color buffer
constexpr uint32_t kTypeLedGetBrightness = 0x04u;    // 4: byte[0]: bit 7 = on/off, bits 0..6 = level
constexpr uint32_t kTypeLedSetBrightness = 0x05u;    // 5: 4-byte payload, byte[0] = brightness/power

// kUsbTypeCControl (0x2000B) CommandTypes
constexpr uint32_t kTypeUsbTypeCStatus = 0x01u;      // 1: USB-C charging scenario

constexpr size_t kFourZoneColorOffset = 25;
constexpr size_t kFourZoneCount = 4;
constexpr size_t kFourZoneBufferSize = 128;
}  // namespace wmi_cmd

enum class GpuMode : uint8_t {
    Hybrid = 0,
    Discrete = 1,
    Optimus = 2,
    Uma = 3,
    Unknown = 0xFF,
};

enum GpuSupportBits : uint8_t {
    kGpuSupportNone = 0x00,
    kGpuSupportUma = 0x01,
    kGpuSupportHybrid = 0x02,
    kGpuSupportDiscrete = 0x04,
    kGpuSupportDds = 0x08,
};

enum class ThermalPolicyVersion : uint8_t {
    V0 = 0,  // Legacy OMEN/Victus: 0x00=Default, 0x01=Perf, 0x02=Cool, 0x03=Quiet
    V1 = 1,  // Modern OMEN/Victus: 0x30=Balanced/Eco, 0x31=Perf, 0x50=Cool/Quiet
};

enum class ThermalProfile : uint8_t {
    Eco = 0,
    Cool = 1,
    Balanced = 2,
    Performance = 3,
    Quiet = 4,
    Unleashed = 5,
    Unknown = 0xFF,
};

enum class FanRole : uint8_t {
    Unsupported = 0,
    Cpu = 1,
    Gpu = 2,
    Exhaust = 3,
    Pump = 4,
    Intake = 5,
    Vrm = 6,
};

// Matches HP.Omen.Core.Model.Device.Enums.NbKeyboardLightingType across OMEN & Victus.
enum class KeyboardLightingType : uint8_t {
    Normal = 0,
    FourZoneWithNumpad = 1,
    FourZoneWithoutNumpad = 2,
    RgbPerKey = 3,
    OneZoneWithNumpad = 4,
    OneZoneWithoutNumpad = 5,
    FourZoneMcuWithNumpad = 6,
    FourZoneMcuWithoutNumpad = 7,
    LegacyFourZone = 0xFE,  // Detected via legacy 0x20009/Type 1 fallback
    Unknown = 0xFF,
};

struct RgbColor {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;

    bool operator==(const RgbColor& other) const {
        return r == other.r && g == other.g && b == other.b;
    }
    bool operator!=(const RgbColor& other) const { return !(*this == other); }
};

// Physical zone mapping on HP OMEN/Victus WMI RGB keyboards:
//   4-Zone: [0]=Right/Numpad, [1]=Center, [2]=Left, [3]=WASD
//   1-Zone: [0]=All Keys (bytes 25..27)
struct FourZoneColors {
    std::array<RgbColor, 4> zones{};
};

struct BacklightState {
    bool enabled = false;
    uint8_t brightness = 100;  // 0..100
    uint8_t raw_byte = 0;
};

struct SystemDesignData {
    bool valid = false;
    uint16_t shipping_adapter_watts = 0;
    uint8_t byte2_raw = 0;
    ThermalPolicyVersion thermal_policy_version = ThermalPolicyVersion::V0;
    bool sw_fan_control_supported = false;
    bool extreme_mode_supported = false;
    bool extreme_mode_unlocked = false;
    bool dt_bios_fan_control = false;          // byte[4] bit 3 (desktop BIOS owns fans)
    bool two_byte_power_limit_supported = false;
    uint8_t default_pl4_watts = 0;             // byte[5] (Intel 1-byte default PL4)
    bool bios_defined_oc_supported = false;    // byte[6] bit 0 (AMD PBO / BIOS OC)
    uint8_t gpu_support_mask = 0;              // byte[7]
    uint8_t default_concurrent_tdp = 0;        // byte[8] (baseline TPP watts)
    uint8_t load_line_levels = 0;              // byte[9] low nibble (CPU LLC levels)
    uint8_t default_load_line = 0;             // byte[9] high nibble (CPU LLC default)
    uint8_t sensor_mask = 0;                   // byte[10]: bit0=IR,1=Board,2=PCH,3=VR,4=NbAmb
    bool use_board_sensor_as_ir = false;       // byte[10]: bit0==0 && bit1!=0 (2026+ laptops)
    bool hotkey_fn_p_flag = false;             // byte[11] bit 0
    bool hotkey_fn_f1_flag = false;            // byte[11] bit 1
    std::vector<uint8_t> raw;
};

struct BiosPowerLimits {
    uint16_t pl1_watts = 65;
    uint16_t pl2_watts = 95;
    uint16_t pl4_watts = 140;
    uint16_t icc_max_amps = 140;

    bool operator==(const BiosPowerLimits&) const = default;
};

struct FanTableRow {
    std::vector<uint8_t> fan_levels;  // 100-RPM units per fan (e.g. 22 => 2200 RPM)
    uint8_t acoustic_db = 0;
};

struct FanTable {
    uint8_t num_fans = 0;
    std::vector<FanTableRow> rows;

    bool valid() const { return num_fans > 0 && !rows.empty(); }
    uint8_t MinFan0Level() const {
        return (valid() && !rows.front().fan_levels.empty()) ? rows.front().fan_levels[0] : 0;
    }
    uint8_t MaxFan0Level() const {
        return (valid() && !rows.back().fan_levels.empty()) ? rows.back().fan_levels[0] : 0;
    }
};

struct GpuPowerState {
    bool ctgp = false;        // Custom TGP (higher GPU power budget)
    bool ppab = false;        // NVIDIA Dynamic Boost (PPAB)
    uint8_t dstate = 1;       // D1 (highest) .. D5 (lowest)
    uint8_t gps = 87;         // GPU thermal target (0x57 = 87 C, verified from HP GpuData.GPS_MAX)
};

struct ProfilePowerTarget {
    uint16_t pl1_watts = 55;
    uint16_t pl2_watts = 75;
    uint8_t concurrent_tdp = 0;  // 0 = skip 0x20008/0x29 byte[3]
};

struct BiosSensors {
    int ir_temp_c = -1;          // Sensor 0: IR / skin temperature
    int ambient_temp_c = -1;     // Sensor 1: Board / ambient
    int pch_temp_c = -1;         // Sensor 2: PCH / chipset
    int vrm_temp_c = -1;         // Sensor 3: VRM
    int nb_ambient_temp_c = -1;  // Sensor 4: Notebook ambient
};

enum class SmartAdapterStatus : uint8_t {
    NotSupported = 0,
    MeetsRequirement = 1,
    BelowRequirement = 2,
    BatteryPower = 3,
    NotFunctioning = 4,
    ConnectedTypeC = 5,
    Unknown = 0xFF,
};

struct AdapterStatusInfo {
    bool valid = false;
    SmartAdapterStatus status = SmartAdapterStatus::Unknown;
    bool supports_barrel = false;
    int usbc_design_watts = 0;
    int adapter_watts = 0;
    bool low_wattage = false;
};

struct PowerDiagnostics {
    bool has_adapter = false;
    int adapter_watts = 0;
    SmartAdapterStatus adapter_status = SmartAdapterStatus::Unknown;
    bool low_wattage_adapter = false;
    bool has_usbc = false;
    uint8_t usbc_scenario = 0;
    bool has_power_data = false;
    uint8_t pl4_watts = 0;
    uint8_t concurrent_tdp = 0;
    bool has_protection = false;
    bool ocp_active = false;
    bool otp_active = false;
    bool has_throttling = false;
    bool thermal_throttling = false;
};

struct MemoryXmpInfo {
    bool valid = false;
    uint8_t mode_index = 0;
    bool hp_certified = false;
    std::vector<uint16_t> speeds_mhz;
};

// Runtime-discovered capabilities for ANY HP OMEN or HP Victus device.
struct OmenCapabilities {
    SystemDesignData design{};
    bool is_desktop = false;
    bool gpu_switcher_supported = false;
    bool gpu_switcher_legacy = false;
    uint8_t gpu_support_mask = 0;

    uint8_t fan_count = 0;
    std::vector<FanRole> fan_roles;
    bool max_fan_supported = false;
    bool sw_fan_control_supported = false;
    bool desktop_sw_fan_supported = false;
    bool clean_creek_supported = false;
    uint16_t clean_creek_fan_mask = 0;
    bool legacy_clean_creek_supported = false;
    FanTable fan_table{};

    bool load_line_supported = false;
    uint8_t current_load_line = 0;
    MemoryXmpInfo memory_xmp{};

    bool gpu_power_supported = false;

    KeyboardLightingType kb_type = KeyboardLightingType::Unknown;
    uint8_t wmi_rgb_zone_count = 0;  // 0, 1 (Victus/1-zone), or 4 (4-zone OMEN/Victus)
    bool wmi_backlight_supported = false;
};

// Formatting & parsing helpers.
const wchar_t* GpuModeName(GpuMode mode);
const wchar_t* GpuModeDescription(GpuMode mode);
bool ParseGpuMode(const std::wstring& text, GpuMode& out);
bool IsGpuModeSupported(uint8_t support_mask, GpuMode mode);
std::wstring FormatGpuSupportMask(uint8_t mask);

const wchar_t* ThermalPolicyVersionName(ThermalPolicyVersion ver);
const wchar_t* ThermalProfileName(ThermalProfile profile);
bool ParseThermalProfile(const std::wstring& text, ThermalProfile& out);

const wchar_t* FanRoleName(FanRole role);
const wchar_t* KeyboardLightingTypeName(KeyboardLightingType type);
uint8_t ZoneCountForLightingType(KeyboardLightingType type);
const wchar_t* ZoneDisplayName(size_t index);
const wchar_t* UsbTypeCScenarioName(uint8_t code);
const wchar_t* SmartAdapterStatusName(SmartAdapterStatus status);
bool IsIntelCpuName(const std::wstring& cpu_name);

bool ParseHexColor(const std::wstring& text, RgbColor& out);
std::wstring FormatHexColor(const RgbColor& c);

// Pure protocol encode/decode helpers (unit-tested without hardware).
SystemDesignData DecodeSystemDesignData(
    const std::vector<uint8_t>& buf,
    const std::wstring& board_id = L"");
AdapterStatusInfo DecodeAdapterStatus(const std::vector<uint8_t>& buf);
bool DecodeThermalThrottling(const std::vector<uint8_t>& buf);
uint8_t EncodeThermalPolicyByte(ThermalProfile profile, ThermalPolicyVersion ver);
FanTable ParseFanTable(const std::vector<uint8_t>& buf);
// Maps a target CPU fan speed (100-RPM units, 0 = idle stop) to all fans using HP's
// SwFanControlTable.GetSameLevelFans differential offset formula.
std::vector<uint8_t> FanLevelsForCpuRpm(const FanTable& table, uint8_t cpu_level_100rpm);
std::vector<uint8_t> FanLevelsForPercent(const FanTable& table, uint8_t percent);
std::vector<FanRole> DecodeFanRoles(
    const std::vector<uint8_t>& buf,
    bool* out_clean_creek = nullptr,
    uint16_t* out_clean_creek_mask = nullptr);

// Pure BIOS power limit & CleanCreek reverse-fan encoders (unit-tested without hardware).
void SanitizeBiosPowerLimits(BiosPowerLimits& p, uint16_t max_psu_watts, bool two_byte_supported);
GpuPowerState GpuPowerForProfile(ThermalProfile profile);
ProfilePowerTarget ProfilePowerDefaults(
    ThermalProfile profile,
    uint16_t max_psu_watts,
    bool two_byte_supported,
    uint8_t default_concurrent_tdp = 0);
std::vector<uint8_t> EncodePowerLimits1Byte(uint8_t pl1_watts, uint8_t pl2_watts, bool is_intel = false);
std::vector<uint8_t> EncodeConcurrentTdp1Byte(uint8_t tpp_watts);
std::vector<uint8_t> EncodePl41Byte(uint8_t pl4_watts);
std::vector<uint8_t> EncodePowerLimits2Byte(uint16_t pl1_watts, uint16_t pl2_watts);
std::vector<uint8_t> EncodePl42Byte(uint16_t pl4_watts);
std::vector<uint8_t> EncodeIccMaxPayload(uint16_t icc_amps);
std::vector<uint8_t> EncodeLoadLinePayload(uint8_t level);
uint8_t DecodeLoadLineResponse(const std::vector<uint8_t>& buf);
MemoryXmpInfo DecodeMemoryXmpInfo(const std::vector<uint8_t>& buf);
std::vector<uint8_t> EncodeDesktopFanLevels(const std::vector<uint8_t>& levels_pct);
std::vector<uint8_t> EncodeCleanCreekStartLevels(uint8_t fan_count, uint16_t cc_mask, uint8_t speed_100rpm);
std::vector<uint8_t> EncodeCleanCreekStopLevels(uint8_t fan_count, uint16_t cc_mask);
bool CheckCleanCreekSafety(
    bool on_ac_power,
    int cpu_temp_c,
    int gpu_temp_c,
    int ir_temp_c,
    std::wstring& out_reason);

bool DecodeFourZoneBuffer(const std::vector<uint8_t>& buf, FourZoneColors& out);
bool EncodeFourZoneBuffer(std::vector<uint8_t>& in_out_buf, const FourZoneColors& colors);
uint8_t EncodeGpuModeByte(GpuMode mode, bool no_reboot_flag);
GpuMode DecodeGpuModeByte(uint8_t raw_byte, bool* out_no_reboot_flag = nullptr);
uint8_t EncodeBrightnessByte(bool enabled, uint8_t brightness);
BacklightState DecodeBrightnessByte(uint8_t raw_byte);

// High-level generic HP OMEN & Victus hardware controller backed by HpWmiBios.
class OmenHardware {
public:
    explicit OmenHardware(HpWmiBios& bios) : bios_(bios) {}

    // Generic capability auto-discovery (read-only BIOS probes).
    void ProbeCapabilities(
        OmenCapabilities& out,
        const std::wstring& board_id = L"",
        bool is_desktop = false);

    // System Design Data
    bool GetSystemDesignData(SystemDesignData& out, const std::wstring& board_id, std::wstring& err);

    // GPU MUX Switcher
    bool GetSupportedGpuModes(uint8_t& out_mask, bool& out_legacy, std::wstring& err);
    bool GetGpuMode(GpuMode& out_mode, bool& out_no_reboot_flag, std::wstring& err);
    bool SetGpuMode(GpuMode mode, bool force, bool no_reboot_flag, std::wstring& err);

    // Thermal / Performance Profile
    bool SetThermalProfile(
        ThermalProfile profile,
        ThermalPolicyVersion ver,
        bool fan_control_by_bios,
        std::wstring& err);
    bool SetThermalPolicyRaw(uint8_t policy_byte, bool fan_control_by_bios, std::wstring& err);

    // Fan Control & Telemetry
    bool GetFanCountAndProtection(uint8_t& out_fans, bool& out_ocp, bool& out_otp, std::wstring& err);
    // HP EC 30-second watchdog heartbeat (0x20008 / 0x10, matches PowerControlBase.GetNumOfFan).
    bool SendHeartbeat(bool& out_ocp, bool& out_otp, std::wstring& err);
    bool GetFanRoles(
        std::vector<FanRole>& out_roles,
        bool& out_clean_creek,
        std::wstring& err,
        uint16_t* out_clean_creek_mask = nullptr);
    bool GetFanTable(FanTable& out_table, std::wstring& err);
    bool GetFanSpeeds(std::vector<uint32_t>& out_rpms, std::wstring& err, uint8_t expected_fan_count = 0);
    bool GetMaxFan(bool& out_on, std::wstring& err);
    bool SetMaxFan(bool on, std::wstring& err);
    // Disables Max Fan and clears fanControlByBios (0x20008/0x1A byte[2]=0) so BIOS EC
    // yields fan ownership cleanly to software 0x20008/0x2E writes.
    bool EnterSoftwareFanControl(ThermalProfile profile, ThermalPolicyVersion ver, std::wstring& err);
    bool SetFanLevels(const std::vector<uint8_t>& levels_100rpm, std::wstring& err);
    bool SetFanPercent(uint8_t percent, const FanTable& table, std::wstring& err);
    bool SetFanPercent(
        uint8_t percent,
        const FanTable& table,
        ThermalProfile profile,
        ThermalPolicyVersion ver,
        std::wstring& err);
    bool SetFanAuto(ThermalProfile profile, ThermalPolicyVersion ver, std::wstring& err);
    // Desktop 7-slot per-fan duty control (0x20008 / 0x2D Get, 0x32 Set; 0xFF = leave unchanged).
    bool GetDesktopFanLevels(std::vector<uint8_t>& out_levels, std::wstring& err);
    bool SetDesktopFanLevels(const std::vector<uint8_t>& levels_pct, std::wstring& err);

    // CleanCreek Reverse-Fan Dust Cleaning (Modern 0x20008/0x2E bit7 + Legacy 0x01/0x02 0x2C)
    bool IsLegacyCleanCreekSupported(bool& out_supported, std::wstring& err);
    bool TriggerLegacyCleanCreek(std::wstring& err);
    bool StartModernCleanCreek(uint8_t fan_count, uint16_t cc_mask, uint8_t speed_100rpm, std::wstring& err);
    bool StopModernCleanCreek(
        uint8_t fan_count,
        uint16_t cc_mask,
        ThermalProfile profile,
        ThermalPolicyVersion ver,
        std::wstring& err);

    // BIOS Unleashed CPU Power Limits (PL1 / PL2 / PL4 / IccMax / Concurrent TDP via 0x20008 0x29 & 0x37)
    bool SetCpuPowerLimits(
        uint16_t pl1_watts,
        uint16_t pl2_watts,
        bool use_two_byte,
        std::wstring& err,
        bool is_intel = false);
    bool SetConcurrentTdp(uint8_t tpp_watts, std::wstring& err);
    bool SetCpuPl4(uint16_t pl4_watts, bool use_two_byte, std::wstring& err);
    bool SetCpuIccMax(uint16_t icc_amps, std::wstring& err);
    // CPU Load-Line Calibration (0x20008 / 0x36 Get & 0x37 Set, sub-command 0x00 0x0D)
    bool GetLoadLine(uint8_t& out_level, std::wstring& err);
    bool SetLoadLine(uint8_t level, uint8_t max_levels, std::wstring& err);
    // BIOS Memory XMP Certification & Supported Speeds (0x20008 / 0x18)
    bool GetMemoryXmpInfo(MemoryXmpInfo& out_info, std::wstring& err);

    // GPU Power (cTGP / Dynamic Boost PPAB / D-state)
    bool GetGpuPower(GpuPowerState& out_state, std::wstring& err);
    bool SetGpuPower(const GpuPowerState& state, std::wstring& err);

    // BIOS Sensors & Power Diagnostics
    // sensor_mask follows SystemDesignData[10] (bits 0..4); 0 probes all 5 sensors.
    BiosSensors GetBiosSensors(uint8_t sensor_mask = 0x1Fu);
    bool GetAdapterStatus(AdapterStatusInfo& out_info, std::wstring& err);
    bool GetThermalThrottling(bool& out_throttling, std::wstring& err);
    PowerDiagnostics GetPowerDiagnostics();

    // Keyboard Lighting (4-Zone, 1-Zone Victus, Legacy 4-Zone, Idle timeout)
    bool GetKeyboardLightingType(KeyboardLightingType& out, std::wstring& err);
    bool GetFourZoneColors(FourZoneColors& out_colors, std::wstring& err);
    bool SetFourZoneColors(const FourZoneColors& colors, std::wstring& err);
    // Fast animation streaming: reads 128-byte BIOS header once, then writes 1 WMI call/frame.
    bool ReadRawFourZoneBuffer(std::vector<uint8_t>& out_buf, std::wstring& err);
    bool WriteFourZoneColorsCached(
        std::vector<uint8_t>& cached_buf,
        const FourZoneColors& colors,
        std::wstring& err);
    bool GetBacklight(BacklightState& out_state, std::wstring& err);
    bool SetBacklight(bool enabled, uint8_t brightness, std::wstring& err);
    bool SetIdleBacklight(bool enabled, std::wstring& err);

private:
    HpWmiBios& bios_;
};

}  // namespace badomen
