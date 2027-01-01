// What is strength if there is no weight to carry
// What is the will to move, if it's not you I'll see


#include "hid_lighting.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <setupapi.h>

#include <algorithm>
#include <cstring>
#include <cwctype>

namespace badomen {

namespace {

constexpr uint16_t kUsagePageLighting = 0x0059;
constexpr uint16_t kUsageLampArray = 0x0001;
constexpr uint16_t kUsageLampArrayAttributesReport = 0x0002;
constexpr uint16_t kUsageLampRangeUpdateReport = 0x0060;
constexpr uint16_t kUsageLampArrayControlReport = 0x0070;

bool IsKnownRgbVendor(uint16_t vid) {
    return vid == 0x03F0 ||  // HP
           vid == 0x0461 ||  // Primax (HP OMEN MCU keyboards)
           vid == 0x04F2 ||  // Chicony (HP OMEN/Victus keyboards)
           vid == 0x048D ||  // ITE Tech (Per-key RGB controllers)
           vid == 0x0951 ||  // HyperX / Kingston
           vid == 0x1038;    // SteelSeries
}

std::wstring ToLower(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(towlower(c));
    return s;
}

void InspectLampArrayReports(HANDLE h, PHIDP_PREPARSED_DATA preparsed, const HIDP_CAPS& caps, HidLightingDevice& dev) {
    // Find Feature report IDs for LampArrayAttributesReport (0x02), LampRangeUpdateReport (0x60), LampArrayControlReport (0x70).
    uint8_t attr_report_id = 0;

    if (caps.NumberFeatureValueCaps > 0) {
        USHORT count = caps.NumberFeatureValueCaps;
        std::vector<HIDP_VALUE_CAPS> vcaps(count);
        if (HidP_GetValueCaps(HidP_Feature, vcaps.data(), &count, preparsed) == HIDP_STATUS_SUCCESS) {
            for (USHORT i = 0; i < count; ++i) {
                if (vcaps[i].UsagePage != kUsagePageLighting) continue;
                uint16_t link_usage = vcaps[i].LinkUsage;
                if (link_usage == kUsageLampArrayAttributesReport && attr_report_id == 0) {
                    attr_report_id = vcaps[i].ReportID;
                } else if (link_usage == kUsageLampRangeUpdateReport && dev.report_id_range == 0) {
                    dev.report_id_range = vcaps[i].ReportID;
                } else if (link_usage == kUsageLampArrayControlReport && dev.report_id_control == 0) {
                    dev.report_id_control = vcaps[i].ReportID;
                }
            }
        }
    }

    if (caps.NumberFeatureButtonCaps > 0) {
        USHORT count = caps.NumberFeatureButtonCaps;
        std::vector<HIDP_BUTTON_CAPS> bcaps(count);
        if (HidP_GetButtonCaps(HidP_Feature, bcaps.data(), &count, preparsed) == HIDP_STATUS_SUCCESS) {
            for (USHORT i = 0; i < count; ++i) {
                if (bcaps[i].UsagePage != kUsagePageLighting) continue;
                if (bcaps[i].LinkUsage == kUsageLampArrayControlReport && dev.report_id_control == 0) {
                    dev.report_id_control = bcaps[i].ReportID;
                }
            }
        }
    }

    // Read LampArrayAttributesReport to obtain LampCount (uint16 at byte offset 1..2 after ReportID).
    if (attr_report_id != 0 && caps.FeatureReportByteLength >= 3) {
        std::vector<uint8_t> buf(caps.FeatureReportByteLength, 0);
        buf[0] = attr_report_id;
        if (HidD_GetFeature(h, buf.data(), static_cast<ULONG>(buf.size()))) {
            dev.lamp_count = static_cast<uint16_t>(buf[1] | (static_cast<uint16_t>(buf[2]) << 8));
        }
    }
}

}  // namespace

std::vector<HidLightingDevice> EnumerateHidLightingDevices() {
    std::vector<HidLightingDevice> results;

    GUID hid_guid{};
    HidD_GetHidGuid(&hid_guid);

    HDEVINFO info = SetupDiGetClassDevsW(&hid_guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (info == INVALID_HANDLE_VALUE) {
        return results;
    }

    SP_DEVICE_INTERFACE_DATA iface{};
    iface.cbSize = sizeof(iface);

    for (DWORD idx = 0; SetupDiEnumDeviceInterfaces(info, nullptr, &hid_guid, idx, &iface); ++idx) {
        DWORD needed = 0;
        SetupDiGetDeviceInterfaceDetailW(info, &iface, nullptr, 0, &needed, nullptr);
        if (needed == 0) continue;

        std::vector<uint8_t> detail_buf(needed, 0);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(detail_buf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);

        if (!SetupDiGetDeviceInterfaceDetailW(info, &iface, detail, needed, nullptr, nullptr)) {
            continue;
        }

        std::wstring path = detail->DevicePath;
        HANDLE h = CreateFileW(
            path.c_str(),
            GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            h = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, OPEN_EXISTING, 0, nullptr);
        }
        if (h == INVALID_HANDLE_VALUE) continue;

        HIDD_ATTRIBUTES attrs{};
        attrs.Size = sizeof(attrs);
        bool has_attrs = HidD_GetAttributes(h, &attrs) != FALSE;

        PHIDP_PREPARSED_DATA preparsed = nullptr;
        HIDP_CAPS caps{};
        bool has_caps = HidD_GetPreparsedData(h, &preparsed) &&
                        HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS;

        bool is_lamp = has_caps && caps.UsagePage == kUsagePageLighting && caps.Usage == kUsageLampArray;
        bool is_vendor_rgb = has_attrs && has_caps &&
                             IsKnownRgbVendor(attrs.VendorID) &&
                             caps.UsagePage >= 0xFF00;

        if (is_lamp || is_vendor_rgb) {
            HidLightingDevice dev{};
            dev.path = path;
            dev.vid = has_attrs ? attrs.VendorID : 0;
            dev.pid = has_attrs ? attrs.ProductID : 0;
            dev.usage_page = caps.UsagePage;
            dev.usage = caps.Usage;
            dev.feature_report_len = caps.FeatureReportByteLength;
            dev.output_report_len = caps.OutputReportByteLength;
            dev.is_lamp_array = is_lamp;
            std::wstring lower_path = ToLower(path);
            dev.is_virtual_vhf = (lower_path.find(L"vhf") != std::wstring::npos);

            wchar_t str_buf[128]{};
            if (HidD_GetManufacturerString(h, str_buf, sizeof(str_buf))) {
                dev.manufacturer = str_buf;
            }
            if (HidD_GetProductString(h, str_buf, sizeof(str_buf))) {
                dev.product = str_buf;
            }

            if (is_lamp) {
                InspectLampArrayReports(h, preparsed, caps, dev);
            }

            results.push_back(std::move(dev));
        }

        if (preparsed) HidD_FreePreparsedData(preparsed);
        CloseHandle(h);
    }

    SetupDiDestroyDeviceInfoList(info);
    return results;
}

bool SetLampArrayAutonomous(const HidLightingDevice& dev, bool autonomous, std::wstring& err) {
    if (!dev.is_lamp_array || dev.report_id_control == 0 || dev.feature_report_len < 2) {
        err = L"Device does not expose LampArrayControlReport.";
        return false;
    }
    HANDLE h = CreateFileW(
        dev.path.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        err = L"Failed to open HID LampArray device.";
        return false;
    }

    uint8_t stack_buf[64]{};
    std::vector<uint8_t> heap_buf;
    uint8_t* report = stack_buf;
    if (dev.feature_report_len > sizeof(stack_buf)) {
        heap_buf.assign(dev.feature_report_len, 0);
        report = heap_buf.data();
    }
    report[0] = dev.report_id_control;
    report[1] = autonomous ? 1 : 0;
    BOOL ok = HidD_SetFeature(h, report, static_cast<ULONG>(dev.feature_report_len));
    CloseHandle(h);
    if (!ok) {
        err = L"HidD_SetFeature(LampArrayControlReport) failed.";
        return false;
    }
    return true;
}

bool SetLampArraySolidColor(
    const HidLightingDevice& dev,
    uint8_t r,
    uint8_t g,
    uint8_t b,
    uint8_t intensity,
    std::wstring& err,
    bool take_control) {
    if (!dev.is_lamp_array || dev.lamp_count == 0 || dev.report_id_range == 0 || dev.feature_report_len < 10) {
        err = L"HID LampArray device does not support LampRangeUpdateReport.";
        return false;
    }

    // Open the HID handle once for both control and color update reports.
    HANDLE h = CreateFileW(
        dev.path.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        err = L"Failed to open HID LampArray device.";
        return false;
    }

    uint8_t stack_buf[64]{};
    std::vector<uint8_t> heap_buf;
    uint8_t* report = stack_buf;
    if (dev.feature_report_len > sizeof(stack_buf)) {
        heap_buf.assign(dev.feature_report_len, 0);
        report = heap_buf.data();
    }

    // Take host control (AutonomousMode = 0) on the same handle if supported.
    if (take_control && dev.report_id_control != 0 && dev.feature_report_len >= 2) {
        report[0] = dev.report_id_control;
        report[1] = 0;
        HidD_SetFeature(h, report, static_cast<ULONG>(dev.feature_report_len));
        std::memset(report, 0, dev.feature_report_len);
    }

    // USB-IF HID Lighting & Illumination LampRangeUpdateReport layout:
    //   byte 0     : ReportID
    //   byte 1     : LampUpdateFlags (bit 0 = UpdateComplete = 1)
    //   bytes 2..3 : LampIdStart (uint16 LE = 0)
    //   bytes 4..5 : LampIdEnd (uint16 LE = lamp_count - 1)
    //   byte 6     : RedUpdateChannel
    //   byte 7     : GreenUpdateChannel
    //   byte 8     : BlueUpdateChannel
    //   byte 9     : IntensityUpdateChannel
    uint16_t end_id = static_cast<uint16_t>(dev.lamp_count - 1);
    report[0] = dev.report_id_range;
    report[1] = 0x01;  // LampUpdateComplete
    report[2] = 0x00;
    report[3] = 0x00;
    report[4] = static_cast<uint8_t>(end_id & 0xFF);
    report[5] = static_cast<uint8_t>((end_id >> 8) & 0xFF);
    report[6] = r;
    report[7] = g;
    report[8] = b;
    report[9] = intensity;

    BOOL ok = HidD_SetFeature(h, report, static_cast<ULONG>(dev.feature_report_len));
    CloseHandle(h);
    if (!ok) {
        err = L"HidD_SetFeature(LampRangeUpdateReport) failed.";
        return false;
    }
    return true;
}

}  // namespace badomen
