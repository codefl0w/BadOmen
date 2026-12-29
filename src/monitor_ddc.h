#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace badomen {

// Standard MCCS / DDC-CI VCP codes supported across external monitors (HP OMEN and generic displays).
namespace vcp {
constexpr uint8_t kBrightness = 0x10;
constexpr uint8_t kContrast = 0x12;
constexpr uint8_t kColorPreset = 0x14;
constexpr uint8_t kInputSource = 0x60;
}  // namespace vcp

enum class MonitorInput : uint8_t {
    DisplayPort1 = 0x0F,
    DisplayPort2 = 0x10,
    Hdmi1 = 0x11,
    Hdmi2 = 0x12,
    UsbC = 0x1B,
    Unknown = 0x00,
};

enum class MonitorColorPreset : uint8_t {
    Srgb = 0x01,
    Warm6500K = 0x05,
    Neutral7500K = 0x06,
    Cool9300K = 0x08,
    User = 0x0B,
    Unknown = 0x00,
};

struct ExternalMonitorInfo {
    uint32_t index = 0;           // 0-based DDC/CI monitor index
    std::wstring device_name;     // e.g. \\.\DISPLAY2
    std::wstring description;     // Friendly monitor name from EDID / PhysicalMonitor
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t refresh_hz = 0;
    bool is_primary = false;

    bool has_brightness = false;
    uint32_t brightness = 50;
    uint32_t brightness_max = 100;

    bool has_contrast = false;
    uint32_t contrast = 50;
    uint32_t contrast_max = 100;

    bool has_input = false;
    uint8_t input_code = 0;

    bool has_preset = false;
    uint8_t preset_code = 0;
};

const wchar_t* MonitorInputName(uint8_t vcp_code);
bool ParseMonitorInput(const std::wstring& text, uint8_t& out_vcp_code);

const wchar_t* MonitorColorPresetName(uint8_t vcp_code);
bool ParseMonitorColorPreset(const std::wstring& text, uint8_t& out_vcp_code);

// Enumerates all connected external displays responding to DDC/CI (loads dxva2.dll dynamically).
// Internal laptop eDP panels do not answer DDC/CI and are automatically skipped.
std::vector<ExternalMonitorInfo> EnumerateExternalMonitors();

// Sets brightness (0..100%), contrast (0..100%), or raw VCP feature on the indexed external monitor.
bool SetExternalMonitorBrightness(uint32_t monitor_index, uint32_t percent, std::wstring& err);
bool SetExternalMonitorContrast(uint32_t monitor_index, uint32_t percent, std::wstring& err);
bool SetExternalMonitorVcp(uint32_t monitor_index, uint8_t vcp_code, uint32_t value, std::wstring& err);

}  // namespace badomen
