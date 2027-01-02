#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>

struct IWbemLocator;
struct IWbemServices;
struct IWbemClassObject;
struct IEnumWbemClassObject;

namespace badomen {

struct MemoryModuleInfo {
    std::wstring slot;
    std::wstring manufacturer;
    std::wstring part_number;
    std::wstring memory_type;
    uint64_t capacity_mb = 0;
    uint32_t speed_mhz = 0;
};

struct GpuAdapterInfo {
    std::wstring name;
    std::wstring driver_version;
    uint64_t adapter_ram_mb = 0;
};

struct StorageDriveInfo {
    std::wstring model;
    std::wstring interface_type;
    uint64_t size_gb = 0;
};

struct SystemInfo {
    std::wstring manufacturer;
    std::wstring model;
    std::wstring sku;
    std::wstring baseboard_product;
    std::wstring bios_version;
    std::wstring os_caption;
    std::wstring os_build;
    bool is_desktop = false;

    std::wstring cpu_name;
    uint32_t cpu_cores = 0;
    uint32_t cpu_threads = 0;
    uint32_t cpu_max_mhz = 0;
    uint32_t cpu_l2_kb = 0;
    uint32_t cpu_l3_kb = 0;

    std::vector<std::wstring> gpus;
    std::vector<GpuAdapterInfo> gpu_adapters;
    std::vector<MemoryModuleInfo> memory_modules;
    std::vector<StorageDriveInfo> storage_drives;
};

struct BiosSettingItem {
    std::wstring name;
    std::wstring value;
    bool read_only = true;
};

struct BiosEvent {
    uint32_t event_id = 0;
    uint32_t event_data = 0;
};

// Well-known HP BIOS WMI event IDs (from root\wmi -> hpqBEvnt).
namespace bios_event {
constexpr uint32_t kEventBacklightFnF4 = 13;       // EventData: 0=off, 1=on
constexpr uint32_t kEventPerfHotkeyFnP = 27;       // EventData: 7
constexpr uint32_t kDataPerfHotkeyFnP = 7;
constexpr uint32_t kEventHotkey = 29;              // EventData: 8613 (0x21A5) = OMEN Key
constexpr uint32_t kDataOmenKey = 8613;            // 0x21A5
}  // namespace bios_event

struct WmiBiosResult {
    HRESULT hresult = E_FAIL;
    uint32_t bios_return_code = 0xFFFFFFFFu;
    std::vector<uint8_t> data;
    std::wstring error_message;

    bool ok() const {
        return SUCCEEDED(hresult) && bios_return_code == 0;
    }

    bool is_access_denied() const {
        return hresult == static_cast<HRESULT>(0x80041003L) ||
               hresult == E_ACCESSDENIED;
    }
};

// Returns true if the current process token has Administrator privileges.
bool IsProcessElevated();

// Formats a Windows HRESULT or HP BIOS return code into a readable string.
std::wstring FormatHResult(HRESULT hr);
const wchar_t* BiosReturnCodeName(uint32_t code);
std::wstring DescribeBiosEvent(const BiosEvent& ev);

// Queries basic system/GPU info from root\cimv2 (does not require elevation).
bool QuerySystemInfo(SystemInfo& out, std::wstring& err);

// Queries HP_BIOSSetting from root\hp\instrumentedBIOS when populated by firmware.
bool QueryInstrumentedBiosSettings(std::vector<BiosSettingItem>& out, std::wstring& err);

// Direct COM/WMI client for HP's ACPI BIOS WMI interface (root\wmi -> hpqBIntM).
// Generic across HP OMEN and HP Victus models without requiring OMEN Gaming Hub.
class HpWmiBios {
public:
    HpWmiBios() = default;
    ~HpWmiBios();

    HpWmiBios(const HpWmiBios&) = delete;
    HpWmiBios& operator=(const HpWmiBios&) = delete;

    // Connects to root\wmi and locates the hpqBIntM instance dynamically.
    HRESULT Connect(std::wstring& err);
    void Disconnect();
    bool IsConnected() const { return connected_; }
    const std::wstring& InstancePath() const { return instance_path_; }

    // Invokes hpqBIOSInt0 / 4 / 128 / 1024 / 4096 via hpqBDataIn ("SECU").
    WmiBiosResult Execute(
        uint32_t command,
        uint32_t command_type,
        const std::vector<uint8_t>& in_data,
        uint32_t out_size);

    // Subscribes to root\wmi hpqBEvnt notifications (OMEN key, Fn+P, Fn+F4).
    // Call PollEvent() periodically or from a background thread.
    HRESULT StartEventWatch(std::wstring& err);
    void StopEventWatch();
    bool IsWatchingEvents() const { return event_enum_ != nullptr; }

    // Waits up to timeout_ms for a BIOS event. Returns true if an event arrived.
    bool PollEvent(BiosEvent& out_ev, LONG timeout_ms, HRESULT* out_hr = nullptr);

    // Maps an arbitrary payload length to HP BIOS WMI bucket size (0, 4, 128, 1024, 4096).
    static uint32_t RoundPayloadSize(size_t size);
    static const wchar_t* MethodNameForOutSize(uint32_t out_size);

private:
    HRESULT EnsureMethodReady(int bucket_idx);

    IWbemLocator* locator_ = nullptr;
    IWbemServices* services_ = nullptr;
    IEnumWbemClassObject* event_enum_ = nullptr;
    IWbemClassObject* cls_bintm_ = nullptr;
    IWbemClassObject* cls_datain_ = nullptr;
    IWbemClassObject* in_params_def_[5]{};  // lazily cached method signatures for 0, 4, 128, 1024, 4096
    wchar_t* bstr_path_ = nullptr;          // cached BSTR for instance_path_
    wchar_t* bstr_methods_[5]{};            // lazily cached BSTR method names
    void* secu_sa_ = nullptr;               // cached 4-byte "SECU" SAFEARRAY
    std::wstring instance_path_;
    bool connected_ = false;
};

// RAII COM initializer.
class ComScope {
public:
    explicit ComScope(DWORD coinit = COINIT_APARTMENTTHREADED);
    ~ComScope();

    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;

    HRESULT Result() const { return hr_; }

private:
    HRESULT hr_ = E_FAIL;
    bool initialized_ = false;
};

}  // namespace badomen
