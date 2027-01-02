#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace badomen {

// Standard USB-IF HID Lighting & Illumination (Usage Page 0x59, LampArray)
// and vendor HID RGB keyboard discovery. Works without Administrator privileges.

struct HidLightingDevice {
    std::wstring path;
    std::wstring manufacturer;
    std::wstring product;
    uint16_t vid = 0;
    uint16_t pid = 0;
    uint16_t usage_page = 0;
    uint16_t usage = 0;
    uint16_t feature_report_len = 0;
    uint16_t output_report_len = 0;
    bool is_lamp_array = false;     // USB-IF Usage Page 0x59, Usage 0x01
    bool is_virtual_vhf = false;    // Virtual HID Framework (e.g. OMENLighting.sys VHF)
    uint16_t lamp_count = 0;        // Populated when is_lamp_array == true
    uint8_t report_id_range = 0;    // LampRangeUpdateReport ID (if found)
    uint8_t report_id_control = 0;  // LampArrayControlReport ID (if found)
};

// Enumerates HID LampArray devices (UsagePage 0x59) and known HP/HyperX/Primax/Chicony RGB HID endpoints.
std::vector<HidLightingDevice> EnumerateHidLightingDevices();

// Sets all lamps on a standard USB-IF HID LampArray device to a solid RGB color (intensity 0..255).
bool SetLampArraySolidColor(
    const HidLightingDevice& dev,
    uint8_t r,
    uint8_t g,
    uint8_t b,
    uint8_t intensity,
    std::wstring& err,
    bool take_control = true);

// Releases autonomous mode on a LampArray device (returns control to firmware/Windows).
bool SetLampArrayAutonomous(const HidLightingDevice& dev, bool autonomous, std::wstring& err);

// Persistent RAII session for zero-allocation, flicker-free HID LampArray animations.
// Opens the device once, takes host control once, streams frames, and restores autonomous mode on close.
class HidLampSession {
public:
    HidLampSession() = default;
    ~HidLampSession();

    HidLampSession(const HidLampSession&) = delete;
    HidLampSession& operator=(const HidLampSession&) = delete;

    bool Open(const HidLightingDevice& dev, std::wstring& err);
    bool SetSolidColor(uint8_t r, uint8_t g, uint8_t b, uint8_t intensity, std::wstring& err);
    void Close(bool restore_autonomous = true);
    bool IsOpen() const { return handle_ != nullptr; }

private:
    HidLightingDevice dev_{};
    void* handle_ = nullptr;
    void* preparsed_ = nullptr;
    uint16_t range_link_collection_ = 0;
    uint16_t control_link_collection_ = 0;
    bool control_is_button_ = false;
    std::vector<uint8_t> report_buf_;
};

}  // namespace badomen
