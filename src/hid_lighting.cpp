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
constexpr uint16_t kUsageLampCount = 0x0003;
constexpr uint16_t kUsageLampUpdateFlags = 0x0051;
constexpr uint16_t kUsageRedUpdateChannel = 0x0053;
constexpr uint16_t kUsageGreenUpdateChannel = 0x0054;
constexpr uint16_t kUsageBlueUpdateChannel = 0x0055;
constexpr uint16_t kUsageIntensityUpdateChannel = 0x0056;
constexpr uint16_t kUsageLampRangeUpdateReport = 0x0060;
constexpr uint16_t kUsageLampIdStart = 0x0061;
constexpr uint16_t kUsageLampIdEnd = 0x0062;
constexpr uint16_t kUsageLampArrayControlReport = 0x0070;
constexpr uint16_t kUsageAutonomousMode = 0x0071;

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

HANDLE OpenHidDeviceHandle(const std::wstring& path) {
    HANDLE h = CreateFileW(
        path.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        h = CreateFileW(
            path.c_str(),
            0,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr);
    }
    return h;
}

struct LampArrayCollectionInfo {
    uint16_t attr_link = 0;
    uint16_t range_link = 0;
    uint16_t control_link = 0;
    bool control_is_button = false;
};

LampArrayCollectionInfo FindLampArrayCollections(PHIDP_PREPARSED_DATA preparsed, const HIDP_CAPS& caps) {
    LampArrayCollectionInfo info{};
    if (!preparsed) return info;

    if (caps.NumberFeatureValueCaps > 0) {
        USHORT count = caps.NumberFeatureValueCaps;
        std::vector<HIDP_VALUE_CAPS> vcaps(count);
        if (HidP_GetValueCaps(HidP_Feature, vcaps.data(), &count, preparsed) == HIDP_STATUS_SUCCESS) {
            for (USHORT i = 0; i < count; ++i) {
                if (vcaps[i].UsagePage != kUsagePageLighting) continue;
                uint16_t lu = vcaps[i].LinkUsage;
                if (lu == kUsageLampArrayAttributesReport && info.attr_link == 0) {
                    info.attr_link = vcaps[i].LinkCollection;
                } else if (lu == kUsageLampRangeUpdateReport && info.range_link == 0) {
                    info.range_link = vcaps[i].LinkCollection;
                } else if (lu == kUsageLampArrayControlReport && info.control_link == 0) {
                    info.control_link = vcaps[i].LinkCollection;
                    info.control_is_button = false;
                }
            }
        }
    }

    if (caps.NumberFeatureButtonCaps > 0 && info.control_link == 0) {
        USHORT count = caps.NumberFeatureButtonCaps;
        std::vector<HIDP_BUTTON_CAPS> bcaps(count);
        if (HidP_GetButtonCaps(HidP_Feature, bcaps.data(), &count, preparsed) == HIDP_STATUS_SUCCESS) {
            for (USHORT i = 0; i < count; ++i) {
                if (bcaps[i].UsagePage != kUsagePageLighting) continue;
                if (bcaps[i].LinkUsage == kUsageLampArrayControlReport) {
                    info.control_link = bcaps[i].LinkCollection;
                    info.control_is_button = true;
                    break;
                }
            }
        }
    }
    return info;
}

bool SendControlReportOnHandle(
    HANDLE h,
    PHIDP_PREPARSED_DATA preparsed,
    uint16_t control_link,
    bool control_is_button,
    const HidLightingDevice& dev,
    bool autonomous,
    uint8_t* report,
    size_t report_len,
    std::wstring& err) {
    if (dev.report_id_control == 0 || report_len < 2) {
        err = L"Device does not expose LampArrayControlReport.";
        return false;
    }

    std::memset(report, 0, report_len);
    report[0] = dev.report_id_control;

    bool encoded = false;
    if (preparsed && control_link != 0) {
        if (control_is_button) {
            if (autonomous) {
                USAGE u = kUsageAutonomousMode;
                ULONG cnt = 1;
                encoded = (HidP_SetUsages(HidP_Feature, kUsagePageLighting, control_link,
                                          &u, &cnt, preparsed,
                                          reinterpret_cast<PCHAR>(report),
                                          static_cast<ULONG>(report_len)) == HIDP_STATUS_SUCCESS);
            } else {
                encoded = true;
            }
        } else {
            encoded = (HidP_SetUsageValue(HidP_Feature, kUsagePageLighting, control_link,
                                          kUsageAutonomousMode, autonomous ? 1u : 0u, preparsed,
                                          reinterpret_cast<PCHAR>(report),
                                          static_cast<ULONG>(report_len)) == HIDP_STATUS_SUCCESS);
        }
    }
    if (!encoded) {
        report[0] = dev.report_id_control;
        report[1] = autonomous ? 1 : 0;
    }

    if (!HidD_SetFeature(h, report, static_cast<ULONG>(report_len))) {
        DWORD le = GetLastError();
        err = L"HidD_SetFeature(LampArrayControlReport) failed (error " + std::to_wstring(le) + L").";
        return false;
    }
    return true;
}

bool SendRangeReportOnHandle(
    HANDLE h,
    PHIDP_PREPARSED_DATA preparsed,
    uint16_t range_link,
    const HidLightingDevice& dev,
    uint8_t r,
    uint8_t g,
    uint8_t b,
    uint8_t intensity,
    uint8_t* report,
    size_t report_len,
    std::wstring& err) {
    if (!dev.is_lamp_array || dev.lamp_count == 0 || dev.report_id_range == 0 || report_len < 10) {
        err = L"HID LampArray device does not support LampRangeUpdateReport.";
        return false;
    }

    std::memset(report, 0, report_len);
    report[0] = dev.report_id_range;
    uint16_t end_id = static_cast<uint16_t>(dev.lamp_count - 1);

    bool encoded = false;
    if (preparsed && range_link != 0) {
        auto set_val = [&](USAGE usage, ULONG val) -> bool {
            return HidP_SetUsageValue(HidP_Feature, kUsagePageLighting, range_link,
                                      usage, val, preparsed,
                                      reinterpret_cast<PCHAR>(report),
                                      static_cast<ULONG>(report_len)) == HIDP_STATUS_SUCCESS;
        };
        if (set_val(kUsageLampUpdateFlags, 1u) &&
            set_val(kUsageLampIdStart, 0u) &&
            set_val(kUsageLampIdEnd, end_id) &&
            set_val(kUsageRedUpdateChannel, r) &&
            set_val(kUsageGreenUpdateChannel, g) &&
            set_val(kUsageBlueUpdateChannel, b)) {
            set_val(kUsageIntensityUpdateChannel, intensity);  // Optional on some devices
            encoded = true;
        }
    }

    if (!encoded) {
        std::memset(report, 0, report_len);
        // Standard USB-IF HID Lighting & Illumination LampRangeUpdateReport layout:
        //   byte 0     : ReportID
        //   byte 1     : LampUpdateFlags (bit 0 = UpdateComplete = 1)
        //   bytes 2..3 : LampIdStart (uint16 LE = 0)
        //   bytes 4..5 : LampIdEnd (uint16 LE = lamp_count - 1)
        //   byte 6     : RedUpdateChannel
        //   byte 7     : GreenUpdateChannel
        //   byte 8     : BlueUpdateChannel
        //   byte 9     : IntensityUpdateChannel
        report[0] = dev.report_id_range;
        report[1] = 0x01;
        report[2] = 0x00;
        report[3] = 0x00;
        report[4] = static_cast<uint8_t>(end_id & 0xFFu);
        report[5] = static_cast<uint8_t>((end_id >> 8) & 0xFFu);
        report[6] = r;
        report[7] = g;
        report[8] = b;
        report[9] = intensity;
    }

    if (!HidD_SetFeature(h, report, static_cast<ULONG>(report_len))) {
        DWORD le = GetLastError();
        err = L"HidD_SetFeature(LampRangeUpdateReport) failed (error " + std::to_wstring(le) + L").";
        return false;
    }
    return true;
}

void InspectLampArrayReports(HANDLE h, PHIDP_PREPARSED_DATA preparsed, const HIDP_CAPS& caps, HidLightingDevice& dev) {
    // Find Feature report IDs for LampArrayAttributesReport (0x02), LampRangeUpdateReport (0x60), LampArrayControlReport (0x70).
    uint8_t attr_report_id = 0;
    uint16_t attr_link = 0;

    if (caps.NumberFeatureValueCaps > 0) {
        USHORT count = caps.NumberFeatureValueCaps;
        std::vector<HIDP_VALUE_CAPS> vcaps(count);
        if (HidP_GetValueCaps(HidP_Feature, vcaps.data(), &count, preparsed) == HIDP_STATUS_SUCCESS) {
            for (USHORT i = 0; i < count; ++i) {
                if (vcaps[i].UsagePage != kUsagePageLighting) continue;
                uint16_t link_usage = vcaps[i].LinkUsage;
                if (link_usage == kUsageLampArrayAttributesReport && attr_report_id == 0) {
                    attr_report_id = vcaps[i].ReportID;
                    attr_link = vcaps[i].LinkCollection;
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

    // Read LampArrayAttributesReport to obtain LampCount via HidP_GetUsageValue (fallback: bytes 1..2 LE).
    if (attr_report_id != 0 && caps.FeatureReportByteLength >= 3) {
        std::vector<uint8_t> buf(caps.FeatureReportByteLength, 0);
        buf[0] = attr_report_id;
        if (HidD_GetFeature(h, buf.data(), static_cast<ULONG>(buf.size()))) {
            ULONG parsed_count = 0;
            if (HidP_GetUsageValue(HidP_Feature, kUsagePageLighting, attr_link,
                                   kUsageLampCount, &parsed_count, preparsed,
                                   reinterpret_cast<PCHAR>(buf.data()),
                                   static_cast<ULONG>(buf.size())) == HIDP_STATUS_SUCCESS &&
                parsed_count <= 0xFFFFu) {
                dev.lamp_count = static_cast<uint16_t>(parsed_count);
            } else {
                dev.lamp_count = static_cast<uint16_t>(buf[1] | (static_cast<uint16_t>(buf[2]) << 8));
            }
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
        if (needed < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)) continue;

        std::vector<uint8_t> detail_buf(needed, 0);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(detail_buf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);

        if (!SetupDiGetDeviceInterfaceDetailW(info, &iface, detail, needed, nullptr, nullptr)) {
            continue;
        }

        std::wstring path = detail->DevicePath;
        HANDLE h = OpenHidDeviceHandle(path);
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
            if (HidD_GetManufacturerString(h, str_buf, sizeof(str_buf) - sizeof(wchar_t))) {
                str_buf[127] = L'\0';
                dev.manufacturer = str_buf;
            }
            std::memset(str_buf, 0, sizeof(str_buf));
            if (HidD_GetProductString(h, str_buf, sizeof(str_buf) - sizeof(wchar_t))) {
                str_buf[127] = L'\0';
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
    HANDLE h = OpenHidDeviceHandle(dev.path);
    if (h == INVALID_HANDLE_VALUE) {
        err = L"Failed to open HID LampArray device (error " + std::to_wstring(GetLastError()) + L").";
        return false;
    }

    PHIDP_PREPARSED_DATA preparsed = nullptr;
    HIDP_CAPS caps{};
    LampArrayCollectionInfo col{};
    if (HidD_GetPreparsedData(h, &preparsed)) {
        if (HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS) {
            col = FindLampArrayCollections(preparsed, caps);
        }
    }

    uint8_t stack_buf[256]{};
    std::vector<uint8_t> heap_buf;
    uint8_t* report = stack_buf;
    if (dev.feature_report_len > sizeof(stack_buf)) {
        heap_buf.resize(dev.feature_report_len, 0);
        report = heap_buf.data();
    }

    bool ok = SendControlReportOnHandle(
        h, preparsed, col.control_link, col.control_is_button,
        dev, autonomous, report, dev.feature_report_len, err);

    if (preparsed) HidD_FreePreparsedData(preparsed);
    CloseHandle(h);
    return ok;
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

    HANDLE h = OpenHidDeviceHandle(dev.path);
    if (h == INVALID_HANDLE_VALUE) {
        err = L"Failed to open HID LampArray device (error " + std::to_wstring(GetLastError()) + L").";
        return false;
    }

    PHIDP_PREPARSED_DATA preparsed = nullptr;
    HIDP_CAPS caps{};
    LampArrayCollectionInfo col{};
    if (HidD_GetPreparsedData(h, &preparsed)) {
        if (HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS) {
            col = FindLampArrayCollections(preparsed, caps);
        }
    }

    uint8_t stack_buf[256]{};
    std::vector<uint8_t> heap_buf;
    uint8_t* report = stack_buf;
    if (dev.feature_report_len > sizeof(stack_buf)) {
        heap_buf.resize(dev.feature_report_len, 0);
        report = heap_buf.data();
    }

    if (take_control && dev.report_id_control != 0) {
        std::wstring ctrl_err;
        SendControlReportOnHandle(
            h, preparsed, col.control_link, col.control_is_button,
            dev, false, report, dev.feature_report_len, ctrl_err);
    }

    bool ok = SendRangeReportOnHandle(
        h, preparsed, col.range_link, dev,
        r, g, b, intensity, report, dev.feature_report_len, err);

    if (preparsed) HidD_FreePreparsedData(preparsed);
    CloseHandle(h);
    return ok;
}

HidLampSession::~HidLampSession() {
    Close(true);
}

bool HidLampSession::Open(const HidLightingDevice& dev, std::wstring& err) {
    Close(false);
    if (!dev.is_lamp_array || dev.lamp_count == 0 || dev.report_id_range == 0 || dev.feature_report_len < 10) {
        err = L"HID LampArray device does not support LampRangeUpdateReport.";
        return false;
    }

    HANDLE h = OpenHidDeviceHandle(dev.path);
    if (h == INVALID_HANDLE_VALUE) {
        err = L"Failed to open HID LampArray device (error " + std::to_wstring(GetLastError()) + L").";
        return false;
    }

    PHIDP_PREPARSED_DATA preparsed = nullptr;
    HIDP_CAPS caps{};
    LampArrayCollectionInfo col{};
    if (HidD_GetPreparsedData(h, &preparsed)) {
        if (HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS) {
            col = FindLampArrayCollections(preparsed, caps);
        }
    }

    dev_ = dev;
    handle_ = h;
    preparsed_ = preparsed;
    range_link_collection_ = col.range_link;
    control_link_collection_ = col.control_link;
    control_is_button_ = col.control_is_button;
    report_buf_.assign(dev.feature_report_len, 0);

    if (dev_.report_id_control != 0) {
        std::wstring ctrl_err;
        SendControlReportOnHandle(
            h, preparsed, control_link_collection_, control_is_button_,
            dev_, false, report_buf_.data(), report_buf_.size(), ctrl_err);
    }
    return true;
}

bool HidLampSession::SetSolidColor(uint8_t r, uint8_t g, uint8_t b, uint8_t intensity, std::wstring& err) {
    if (!handle_) {
        err = L"HID LampArray session is not open.";
        return false;
    }
    return SendRangeReportOnHandle(
        static_cast<HANDLE>(handle_),
        static_cast<PHIDP_PREPARSED_DATA>(preparsed_),
        range_link_collection_,
        dev_,
        r, g, b, intensity,
        report_buf_.data(), report_buf_.size(),
        err);
}

void HidLampSession::Close(bool restore_autonomous) {
    if (!handle_) return;
    HANDLE h = static_cast<HANDLE>(handle_);
    auto preparsed = static_cast<PHIDP_PREPARSED_DATA>(preparsed_);
    if (restore_autonomous && dev_.report_id_control != 0 && report_buf_.size() >= 2) {
        std::wstring ignore_err;
        SendControlReportOnHandle(
            h, preparsed, control_link_collection_, control_is_button_,
            dev_, true, report_buf_.data(), report_buf_.size(), ignore_err);
    }
    if (preparsed) HidD_FreePreparsedData(preparsed);
    CloseHandle(h);
    handle_ = nullptr;
    preparsed_ = nullptr;
    range_link_collection_ = 0;
    control_link_collection_ = 0;
    control_is_button_ = false;
    report_buf_.clear();
}

}  // namespace badomen
