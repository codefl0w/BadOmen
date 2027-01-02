// Once with your warmth there was light
// Now I am but a husk
// And my face a thousand burning memories
// I will burn with them

#include "telemetry.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <setupapi.h>
#include <pdh.h>
#include <pdhmsg.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <vector>

namespace badomen {

namespace {

// Minimal NVML C ABI definitions for dynamic loading (no CUDA SDK needed).
using nvmlReturn_t = int;
using nvmlDevice_t = void*;
constexpr nvmlReturn_t kNvmlSuccess = 0;
constexpr unsigned int kNvmlTemperatureGpu = 0;

struct nvmlUtilization_t {
    unsigned int gpu;
    unsigned int memory;
};

struct nvmlMemory_t {
    unsigned long long total;
    unsigned long long free;
    unsigned long long used;
};

using FnNvmlInit = nvmlReturn_t (*)();
using FnNvmlShutdown = nvmlReturn_t (*)();
using FnNvmlGetCount = nvmlReturn_t (*)(unsigned int*);
using FnNvmlGetHandle = nvmlReturn_t (*)(unsigned int, nvmlDevice_t*);
using FnNvmlGetName = nvmlReturn_t (*)(nvmlDevice_t, char*, unsigned int);
using FnNvmlGetDriver = nvmlReturn_t (*)(char*, unsigned int);
using FnNvmlGetTemp = nvmlReturn_t (*)(nvmlDevice_t, unsigned int, unsigned int*);
using FnNvmlGetUtil = nvmlReturn_t (*)(nvmlDevice_t, nvmlUtilization_t*);
using FnNvmlGetPower = nvmlReturn_t (*)(nvmlDevice_t, unsigned int*);
using FnNvmlGetPowerLimit = nvmlReturn_t (*)(nvmlDevice_t, unsigned int*);
using FnNvmlGetClock = nvmlReturn_t (*)(nvmlDevice_t, unsigned int, unsigned int*);
using FnNvmlGetMem = nvmlReturn_t (*)(nvmlDevice_t, nvmlMemory_t*);
constexpr unsigned int kNvmlClockGraphics = 0;
constexpr unsigned int kNvmlClockMem = 2;

// Matches HP DeviceDriverHelper.DisplayAdapterDeviceInterfaceClassGuid & cfgmgr32 D0/D3 check.
constexpr GUID kGuidDisplayInterface = {
    0x5B45201D, 0xF2F2, 0x4F3B, {0x85, 0xBB, 0x30, 0xFF, 0x1F, 0x95, 0x35, 0x99}};
constexpr ULONG kCmDrpDevicePowerData = 31u;
constexpr ULONG kDnHasProblem = 0x00000400u;

using FnCmGetDevNodeStatus = DWORD(WINAPI*)(PULONG, PULONG, DWORD, ULONG);
using FnCmGetDevNodeRegPropW = DWORD(WINAPI*)(DWORD, ULONG, PULONG, PVOID, PULONG, ULONG);

// Windows Power Mode Overlay GUIDs (same ones used by Windows Settings & HP OMEN Hub).
// Best Power Efficiency: {961cc777-2547-4f9d-8174-7d86181b8a7a}
constexpr GUID kGuidBestEfficiency = {
    0x961cc777, 0x2547, 0x4f9d, {0x81, 0x74, 0x7d, 0x86, 0x18, 0x1b, 0x8a, 0x7a}};
// Balanced / Better Performance default: {00000000-0000-0000-0000-000000000000}
constexpr GUID kGuidBalanced = {
    0x00000000, 0x0000, 0x0000, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}};
// Best Performance: {ded574b5-45a0-4f42-8737-46345c09c238}
constexpr GUID kGuidBestPerformance = {
    0xded574b5, 0x45a0, 0x4f42, {0x87, 0x37, 0x46, 0x34, 0x5c, 0x09, 0xc2, 0x38}};

using FnPowerGetActualOverlay = DWORD(WINAPI*)(GUID*);
using FnPowerSetActiveOverlay = DWORD(WINAPI*)(const GUID*);
// Windows 11 native AC/DC user-configured power mode APIs (matches HP PowerManagementHelper).
using FnPowerGetUserMode = DWORD(WINAPI*)(GUID*);
using FnPowerSetUserMode = DWORD(WINAPI*)(const GUID*);

WinPowerOverlay GuidToWinPowerOverlay(const GUID& g) {
    if (IsEqualGUID(g, kGuidBestEfficiency)) return WinPowerOverlay::BestEfficiency;
    if (IsEqualGUID(g, kGuidBestPerformance)) return WinPowerOverlay::BestPerformance;
    return WinPowerOverlay::Balanced;
}

bool IsCurrentlyOnAcPower() {
    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps)) {
        return sps.ACLineStatus != 0;
    }
    return true;
}

uint64_t FileTimeToU64(const FILETIME& ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

std::wstring AnsiToWide(const char* s) {
    if (!s || !*s) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (n <= 1) return L"";
    std::wstring out(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), n);
    return out;
}

std::wstring ToLower(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(towlower(c));
    return s;
}

HMODULE LoadSystemDll(const wchar_t* name) {
    return LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
}

HMODULE LoadNvmlDll() {
    HMODULE mod = LoadSystemDll(L"nvml.dll");
    if (mod) return mod;

    // Fallback for legacy pre-DCH NVIDIA installations under %ProgramFiles%\NVIDIA Corporation\NVSMI.
    wchar_t pf[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        std::wstring full = std::wstring(pf, n) + L"\\NVIDIA Corporation\\NVSMI\\nvml.dll";
        mod = LoadLibraryExW(
            full.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    }
    return mod;
}

}  // namespace

bool IsNvidiaPciHardwareId(const std::wstring& hwid) {
    std::wstring low = ToLower(hwid);
    return low.rfind(L"pci\\ven_10de", 0) == 0;
}

NvDevicePowerState ClassifyDevicePowerState(
    uint32_t devnode_status,
    uint32_t problem_code,
    uint32_t device_power_state) {
    if ((devnode_status & kDnHasProblem) != 0 && problem_code != 0) {
        return NvDevicePowerState::Disabled;
    }
    if (device_power_state == static_cast<uint32_t>(PowerDeviceD0)) {
        return NvDevicePowerState::ActiveD0;
    }
    if (device_power_state >= static_cast<uint32_t>(PowerDeviceD1) &&
        device_power_state <= static_cast<uint32_t>(PowerDeviceD3)) {
        return NvDevicePowerState::SleepingD3;
    }
    return NvDevicePowerState::Unknown;
}

NvmlMonitor::NvmlMonitor() {
    cfgmgr_dll_ = LoadSystemDll(L"cfgmgr32.dll");
    if (cfgmgr_dll_) {
        HMODULE cm = static_cast<HMODULE>(cfgmgr_dll_);
        fn_cm_status_ = reinterpret_cast<void*>(GetProcAddress(cm, "CM_Get_DevNode_Status"));
        fn_cm_reg_prop_ = reinterpret_cast<void*>(GetProcAddress(cm, "CM_Get_DevNode_Registry_PropertyW"));
    }
    has_nv_pci_ = FindNvidiaDevInst();

    // Never call nvmlInit while the dGPU is asleep (or power state unknown on a known
    // NVIDIA PCI device, e.g. cold boot in D3cold) so Hybrid/Optimus dGPU is never woken.
    if (has_nv_pci_) {
        if (QueryPowerState() == NvDevicePowerState::ActiveD0) {
            EnsureNvmlInit();
        }
    } else {
        EnsureNvmlInit();
    }
}

NvmlMonitor::~NvmlMonitor() {
    ShutdownNvml();
    fn_cm_status_ = nullptr;
    fn_cm_reg_prop_ = nullptr;
    if (cfgmgr_dll_) {
        FreeLibrary(static_cast<HMODULE>(cfgmgr_dll_));
        cfgmgr_dll_ = nullptr;
    }
}

bool NvmlMonitor::FindNvidiaDevInst() {
    nv_devinst_ = 0;
    GUID cls = kGuidDisplayInterface;
    HDEVINFO info = SetupDiGetClassDevsW(&cls, nullptr, nullptr, DIGCF_DEVICEINTERFACE | DIGCF_PRESENT);
    if (info == INVALID_HANDLE_VALUE) return false;

    bool found = false;
    SP_DEVINFO_DATA dev_data{};
    dev_data.cbSize = sizeof(dev_data);
    std::vector<wchar_t> buf(2048, L'\0');
    for (DWORD idx = 0; SetupDiEnumDeviceInfo(info, idx, &dev_data); ++idx) {
        DWORD reg_type = 0;
        DWORD req_bytes = 0;
        if (!SetupDiGetDeviceRegistryPropertyW(
                info, &dev_data, SPDRP_HARDWAREID, &reg_type,
                reinterpret_cast<PBYTE>(buf.data()),
                static_cast<DWORD>(buf.size() * sizeof(wchar_t)), &req_bytes) ||
            reg_type != REG_MULTI_SZ) {
            continue;
        }
        const size_t max_chars = std::min<size_t>(buf.size(), req_bytes / sizeof(wchar_t));
        const wchar_t* p = buf.data();
        const wchar_t* end = buf.data() + max_chars;
        while (p < end && *p) {
            size_t len = wcsnlen(p, static_cast<size_t>(end - p));
            std::wstring entry(p, len);
            if (IsNvidiaPciHardwareId(entry)) {
                nv_devinst_ = static_cast<uint32_t>(dev_data.DevInst);
                // Cache friendly device description so Sleeping (D3) still shows the GPU name.
                if (cached_name_.empty()) {
                    wchar_t desc[256]{};
                    DWORD dt = 0, db = 0;
                    if (SetupDiGetDeviceRegistryPropertyW(
                            info, &dev_data, SPDRP_DEVICEDESC, &dt,
                            reinterpret_cast<PBYTE>(desc),
                            static_cast<DWORD>(sizeof(desc) - sizeof(wchar_t)), &db) && desc[0]) {
                        cached_name_ = desc;
                    }
                }
                found = true;
                break;
            }
            p += len + 1;
        }
        if (found) break;
    }
    SetupDiDestroyDeviceInfoList(info);
    return found;
}

NvDevicePowerState NvmlMonitor::QueryPowerState() {
    if (!fn_cm_status_ || !fn_cm_reg_prop_) return NvDevicePowerState::Unknown;
    if (!has_nv_pci_) {
        has_nv_pci_ = FindNvidiaDevInst();
        if (!has_nv_pci_) return NvDevicePowerState::Unknown;
    }

    auto pStatus = reinterpret_cast<FnCmGetDevNodeStatus>(fn_cm_status_);
    auto pRegProp = reinterpret_cast<FnCmGetDevNodeRegPropW>(fn_cm_reg_prop_);

    ULONG dev_status = 0;
    ULONG problem = 0;
    if (pStatus(&dev_status, &problem, nv_devinst_, 0) != 0) {
        // DevInst stale (e.g. driver reload / MUX switch): re-scan once.
        has_nv_pci_ = FindNvidiaDevInst();
        if (!has_nv_pci_ || pStatus(&dev_status, &problem, nv_devinst_, 0) != 0) {
            return NvDevicePowerState::Unknown;
        }
    }

    if ((dev_status & kDnHasProblem) != 0 && problem != 0) {
        return NvDevicePowerState::Disabled;
    }

    CM_POWER_DATA pd{};
    ULONG pd_len = sizeof(pd);
    ULONG reg_type = 0;
    if (pRegProp(nv_devinst_, kCmDrpDevicePowerData, &reg_type, &pd, &pd_len, 0) != 0 ||
        reg_type != REG_BINARY || pd_len < sizeof(CM_POWER_DATA) || pd.PD_Size < sizeof(CM_POWER_DATA)) {
        return NvDevicePowerState::Unknown;
    }

    // Cold-boot D3cold GPUs can report PowerDeviceUnspecified (0) before first D0 power IRP.
    if (pd.PD_MostRecentPowerState == PowerDeviceUnspecified) {
        return NvDevicePowerState::SleepingD3;
    }

    return ClassifyDevicePowerState(dev_status, problem, static_cast<uint32_t>(pd.PD_MostRecentPowerState));
}

bool NvmlMonitor::EnsureNvmlInit() {
    if (ready_) return true;
    if (nvml_init_failed_) return false;
    if (next_init_retry_ms_ != 0 && GetTickCount64() < next_init_retry_ms_) return false;

    HMODULE mod = LoadNvmlDll();
    if (!mod) {
        nvml_init_failed_ = true;
        return false;
    }

    auto init = reinterpret_cast<FnNvmlInit>(GetProcAddress(mod, "nvmlInit_v2"));
    if (!init) init = reinterpret_cast<FnNvmlInit>(GetProcAddress(mod, "nvmlInit"));
    auto get_count = reinterpret_cast<FnNvmlGetCount>(GetProcAddress(mod, "nvmlDeviceGetCount_v2"));
    if (!get_count) get_count = reinterpret_cast<FnNvmlGetCount>(GetProcAddress(mod, "nvmlDeviceGetCount"));
    auto get_handle = reinterpret_cast<FnNvmlGetHandle>(GetProcAddress(mod, "nvmlDeviceGetHandleByIndex_v2"));
    if (!get_handle) get_handle = reinterpret_cast<FnNvmlGetHandle>(GetProcAddress(mod, "nvmlDeviceGetHandleByIndex"));
    auto shutdown = reinterpret_cast<FnNvmlShutdown>(GetProcAddress(mod, "nvmlShutdown"));

    if (!init || !get_count || !get_handle || init() != kNvmlSuccess) {
        FreeLibrary(mod);
        // Transient driver reload / MUX switch can recover later; apply cooldown instead of permanent latch.
        next_init_retry_ms_ = GetTickCount64() + 10000ULL;
        return false;
    }

    unsigned int count = 0;
    nvmlDevice_t dev = nullptr;
    if (get_count(&count) != kNvmlSuccess || count == 0 || get_handle(0, &dev) != kNvmlSuccess || !dev) {
        if (shutdown) shutdown();
        FreeLibrary(mod);
        next_init_retry_ms_ = GetTickCount64() + 10000ULL;
        return false;
    }

    // Cache static GPU name & driver version once per init (zero per-tick queries/allocs).
    auto get_name = reinterpret_cast<FnNvmlGetName>(GetProcAddress(mod, "nvmlDeviceGetName"));
    auto get_driver = reinterpret_cast<FnNvmlGetDriver>(GetProcAddress(mod, "nvmlSystemGetDriverVersion"));
    if (get_name) {
        char name_buf[96]{};
        if (get_name(dev, name_buf, sizeof(name_buf)) == kNvmlSuccess) {
            cached_name_ = AnsiToWide(name_buf);
        }
    }
    if (get_driver) {
        char drv_buf[80]{};
        if (get_driver(drv_buf, sizeof(drv_buf)) == kNvmlSuccess) {
            cached_driver_ = AnsiToWide(drv_buf);
        }
    }

    fn_nvml_shutdown_ = reinterpret_cast<void*>(shutdown);
    fn_nvml_temp_ = reinterpret_cast<void*>(GetProcAddress(mod, "nvmlDeviceGetTemperature"));
    fn_nvml_util_ = reinterpret_cast<void*>(GetProcAddress(mod, "nvmlDeviceGetUtilizationRates"));
    fn_nvml_power_ = reinterpret_cast<void*>(GetProcAddress(mod, "nvmlDeviceGetPowerUsage"));
    void* plim = reinterpret_cast<void*>(GetProcAddress(mod, "nvmlDeviceGetEnforcedPowerLimit"));
    if (!plim) plim = reinterpret_cast<void*>(GetProcAddress(mod, "nvmlDeviceGetPowerManagementLimit"));
    fn_nvml_plim_ = plim;
    fn_nvml_clock_ = reinterpret_cast<void*>(GetProcAddress(mod, "nvmlDeviceGetClockInfo"));
    fn_nvml_mem_ = reinterpret_cast<void*>(GetProcAddress(mod, "nvmlDeviceGetMemoryInfo"));

    dll_ = mod;
    device_ = dev;
    next_init_retry_ms_ = 0;
    ready_ = true;
    return true;
}

void NvmlMonitor::ShutdownNvml() {
    if (dll_) {
        if (ready_ && fn_nvml_shutdown_) {
            auto shutdown = reinterpret_cast<FnNvmlShutdown>(fn_nvml_shutdown_);
            shutdown();
        }
        FreeLibrary(static_cast<HMODULE>(dll_));
        dll_ = nullptr;
        device_ = nullptr;
        ready_ = false;
    }
    fn_nvml_shutdown_ = nullptr;
    fn_nvml_temp_ = nullptr;
    fn_nvml_util_ = nullptr;
    fn_nvml_power_ = nullptr;
    fn_nvml_plim_ = nullptr;
    fn_nvml_clock_ = nullptr;
    fn_nvml_mem_ = nullptr;
}

bool NvmlMonitor::Poll(NvidiaTelemetry& out) {
    out = NvidiaTelemetry{};

    // Guard against waking a Runtime-D3 sleeping dGPU in Hybrid/Optimus mode.
    if (has_nv_pci_) {
        NvDevicePowerState pstate = QueryPowerState();
        if (pstate == NvDevicePowerState::SleepingD3 ||
            (pstate == NvDevicePowerState::Unknown && fn_cm_reg_prop_ != nullptr)) {
            out.available = false;
            out.sleeping = true;
            out.name = cached_name_;
            out.driver_version = cached_driver_;
            return false;
        }
        if (pstate == NvDevicePowerState::Disabled) {
            out.available = false;
            out.sleeping = false;
            return false;
        }
    }

    if (!EnsureNvmlInit() || !dll_ || !device_) return false;

    auto get_temp = reinterpret_cast<FnNvmlGetTemp>(fn_nvml_temp_);
    auto get_util = reinterpret_cast<FnNvmlGetUtil>(fn_nvml_util_);
    auto get_power = reinterpret_cast<FnNvmlGetPower>(fn_nvml_power_);
    auto get_plim = reinterpret_cast<FnNvmlGetPowerLimit>(fn_nvml_plim_);
    auto get_clock = reinterpret_cast<FnNvmlGetClock>(fn_nvml_clock_);
    auto get_mem = reinterpret_cast<FnNvmlGetMem>(fn_nvml_mem_);

    bool any_ok = false;
    bool gpu_lost = false;
    auto check_rc = [&](nvmlReturn_t rc) -> bool {
        if (rc == kNvmlSuccess) {
            any_ok = true;
            return true;
        }
        // 1=UNINITIALIZED, 15=GPU_IS_LOST, 16=RESET_REQUIRED
        if (rc == 1 || rc == 15 || rc == 16) {
            gpu_lost = true;
        }
        return false;
    };

    if (get_temp) {
        unsigned int t = 0;
        if (check_rc(get_temp(device_, kNvmlTemperatureGpu, &t))) {
            out.temp_c = static_cast<int>(t);
        }
    }
    if (!gpu_lost && get_util) {
        nvmlUtilization_t u{};
        if (check_rc(get_util(device_, &u))) {
            out.gpu_util_pct = static_cast<int>(u.gpu);
            out.mem_util_pct = static_cast<int>(u.memory);
        }
    }
    if (!gpu_lost && get_power) {
        unsigned int mw = 0;
        if (check_rc(get_power(device_, &mw))) {
            double w = static_cast<double>(mw) / 1000.0;
            // Filter sporadic NVML overflow spikes (matches HP NvidiaGPU.UpdatePowerAndPCIE).
            if (w <= 600.0) {
                out.power_watts = w;
                last_power_watts_ = w;
            } else {
                out.power_watts = last_power_watts_;
            }
        }
    }
    if (!gpu_lost && get_plim) {
        unsigned int mw = 0;
        if (check_rc(get_plim(device_, &mw)) && mw > 0) {
            out.power_limit_watts = static_cast<double>(mw) / 1000.0;
        }
    }
    if (!gpu_lost && get_clock) {
        unsigned int mhz = 0;
        if (check_rc(get_clock(device_, kNvmlClockGraphics, &mhz))) {
            out.core_clock_mhz = static_cast<int>(mhz);
        }
        if (!gpu_lost && check_rc(get_clock(device_, kNvmlClockMem, &mhz))) {
            out.mem_clock_mhz = static_cast<int>(mhz);
        }
    }
    if (!gpu_lost && get_mem) {
        nvmlMemory_t mem{};
        if (check_rc(get_mem(device_, &mem))) {
            out.vram_used_mb = mem.used / (1024ULL * 1024ULL);
            out.vram_total_mb = mem.total / (1024ULL * 1024ULL);
        }
    }

    if (gpu_lost || !any_ok) {
        // Handle became stale across Sleep/Resume, TDR, or MUX switch: reset for clean re-init.
        ShutdownNvml();
        next_init_retry_ms_ = GetTickCount64() + 5000ULL;
        out = NvidiaTelemetry{};
        return false;
    }

    out.available = true;
    out.sleeping = false;
    out.name = cached_name_;
    out.driver_version = cached_driver_;
    return true;
}

CpuUsageSampler::CpuUsageSampler() {
    Sample();
}

double CpuUsageSampler::Sample() {
    FILETIME idle{}, kernel{}, user{};
    if (!GetSystemTimes(&idle, &kernel, &user)) {
        return -1.0;
    }
    uint64_t i = FileTimeToU64(idle);
    uint64_t k = FileTimeToU64(kernel);
    uint64_t u = FileTimeToU64(user);

    double pct = -1.0;
    if (has_prev_) {
        uint64_t di = i - prev_idle_;
        uint64_t dk = k - prev_kernel_;
        uint64_t du = u - prev_user_;
        uint64_t total = dk + du;
        if (total > 0) {
            double busy = static_cast<double>(total - std::min(di, total));
            pct = (busy * 100.0) / static_cast<double>(total);
        }
    }
    prev_idle_ = i;
    prev_kernel_ = k;
    prev_user_ = u;
    has_prev_ = true;
    return pct;
}

int ConvertAcpiKelvinToCelsius(double raw_kelvin) {
    if (!std::isfinite(raw_kelvin) || raw_kelvin <= 0.0) return -1;
    double c = (raw_kelvin > 1000.0) ? (raw_kelvin / 10.0 - 273.15) : (raw_kelvin - 273.15);
    int ci = static_cast<int>(std::lround(c));
    if (ci < 15 || ci > 115) return -1;
    return ci;
}

AcpiThermalMonitor::AcpiThermalMonitor() {
    using FnOpen = PDH_STATUS(WINAPI*)(LPCWSTR, DWORD_PTR, PDH_HQUERY*);
    using FnAddEn = PDH_STATUS(WINAPI*)(PDH_HQUERY, LPCWSTR, DWORD_PTR, PDH_HCOUNTER*);
    using FnCollect = PDH_STATUS(WINAPI*)(PDH_HQUERY);
    using FnClose = PDH_STATUS(WINAPI*)(PDH_HQUERY);

    HMODULE mod = LoadSystemDll(L"pdh.dll");
    if (!mod) return;

    auto pOpen = reinterpret_cast<FnOpen>(GetProcAddress(mod, "PdhOpenQueryW"));
    auto pAddEn = reinterpret_cast<FnAddEn>(GetProcAddress(mod, "PdhAddEnglishCounterW"));
    auto pCollect = reinterpret_cast<FnCollect>(GetProcAddress(mod, "PdhCollectQueryData"));
    auto pGetArr = reinterpret_cast<void*>(GetProcAddress(mod, "PdhGetFormattedCounterArrayW"));
    auto pClose = reinterpret_cast<FnClose>(GetProcAddress(mod, "PdhCloseQuery"));
    if (!pOpen || !pAddEn || !pCollect || !pGetArr || !pClose) {
        FreeLibrary(mod);
        return;
    }

    PDH_HQUERY q = nullptr;
    PDH_HCOUNTER c = nullptr;
    if (pOpen(nullptr, 0, &q) != ERROR_SUCCESS) {
        FreeLibrary(mod);
        return;
    }

    PDH_STATUS st = pAddEn(q, L"\\Thermal Zone Information(*)\\High Precision Temperature", 0, &c);
    if (st != ERROR_SUCCESS) {
        st = pAddEn(q, L"\\Thermal Zone Information(*)\\Temperature", 0, &c);
    }
    if (st != ERROR_SUCCESS || pCollect(q) != ERROR_SUCCESS) {
        pClose(q);
        FreeLibrary(mod);
        return;
    }

    dll_ = mod;
    query_ = q;
    counter_ = c;
    fn_collect_ = reinterpret_cast<void*>(pCollect);
    fn_get_arr_ = pGetArr;
    fn_close_ = reinterpret_cast<void*>(pClose);
    ready_ = true;
}

AcpiThermalMonitor::~AcpiThermalMonitor() {
    if (dll_) {
        if (fn_close_ && query_) {
            using FnClose = PDH_STATUS(WINAPI*)(PDH_HQUERY);
            reinterpret_cast<FnClose>(fn_close_)(static_cast<PDH_HQUERY>(query_));
        }
        FreeLibrary(static_cast<HMODULE>(dll_));
        dll_ = nullptr;
        query_ = nullptr;
        counter_ = nullptr;
        fn_collect_ = nullptr;
        fn_get_arr_ = nullptr;
        fn_close_ = nullptr;
        ready_ = false;
    }
}

int AcpiThermalMonitor::SampleMaxTempC() {
    if (!ready_ || !fn_collect_ || !fn_get_arr_ || !query_ || !counter_) return -1;
    using FnCollect = PDH_STATUS(WINAPI*)(PDH_HQUERY);
    using FnGetArr = PDH_STATUS(WINAPI*)(PDH_HCOUNTER, DWORD, LPDWORD, LPDWORD, PPDH_FMT_COUNTERVALUE_ITEM_W);

    auto pCollect = reinterpret_cast<FnCollect>(fn_collect_);
    auto pGetArr = reinterpret_cast<FnGetArr>(fn_get_arr_);

    if (pCollect(static_cast<PDH_HQUERY>(query_)) != ERROR_SUCCESS) return -1;

    DWORD buf_sz = 0;
    DWORD count = 0;
    PDH_STATUS st = pGetArr(static_cast<PDH_HCOUNTER>(counter_), PDH_FMT_DOUBLE, &buf_sz, &count, nullptr);
    if (st != static_cast<PDH_STATUS>(PDH_MORE_DATA) || buf_sz == 0 || count == 0) return -1;

    if (scratch_buf_.size() < buf_sz) {
        scratch_buf_.resize(buf_sz);
    }
    auto* items = reinterpret_cast<PPDH_FMT_COUNTERVALUE_ITEM_W>(scratch_buf_.data());
    if (pGetArr(static_cast<PDH_HCOUNTER>(counter_), PDH_FMT_DOUBLE, &buf_sz, &count, items) != ERROR_SUCCESS) {
        return -1;
    }

    int max_c = -1;
    for (DWORD i = 0; i < count; ++i) {
        if (items[i].FmtValue.CStatus == ERROR_SUCCESS ||
            items[i].FmtValue.CStatus == static_cast<DWORD>(PDH_CSTATUS_NEW_DATA)) {
            int c = ConvertAcpiKelvinToCelsius(items[i].FmtValue.doubleValue);
            if (c > max_c) max_c = c;
        }
    }
    return max_c;
}

SystemTelemetry PollSystemTelemetry(
    CpuUsageSampler& cpu,
    NvmlMonitor& nvml,
    AcpiThermalMonitor* acpi_thermal) {
    SystemTelemetry st{};
    st.cpu_usage_pct = cpu.Sample();
    if (acpi_thermal && acpi_thermal->Available()) {
        st.cpu_temp_c = acpi_thermal->SampleMaxTempC();
    }

    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if (GlobalMemoryStatusEx(&mem)) {
        st.ram_total_mb = mem.ullTotalPhys / (1024ULL * 1024ULL);
        st.ram_used_mb = (mem.ullTotalPhys - mem.ullAvailPhys) / (1024ULL * 1024ULL);
        st.ram_load_pct = static_cast<int>(mem.dwMemoryLoad);
    }

    SYSTEM_POWER_STATUS pwr{};
    if (GetSystemPowerStatus(&pwr)) {
        st.on_ac_power = (pwr.ACLineStatus != 0);
        if (pwr.BatteryLifePercent <= 100 && (pwr.BatteryFlag & 128) == 0) {
            st.battery_pct = static_cast<int>(pwr.BatteryLifePercent);
            st.battery_charging = (pwr.BatteryFlag & 8) != 0;
        }
    }

    if (nvml.Available()) {
        nvml.Poll(st.nv);
    }
    return st;
}

bool QueryPrimaryDisplayMode(DisplayModeInfo& out) {
    out = DisplayModeInfo{};
    DEVMODEW cur{};
    cur.dmSize = sizeof(cur);
    if (!EnumDisplaySettingsExW(nullptr, ENUM_CURRENT_SETTINGS, &cur, 0)) {
        return false;
    }
    out.width = cur.dmPelsWidth;
    out.height = cur.dmPelsHeight;
    out.current_hz = cur.dmDisplayFrequency;

    std::vector<uint32_t> rates;
    rates.reserve(8);
    rates.push_back(cur.dmDisplayFrequency);

    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    for (DWORD i = 0; EnumDisplaySettingsExW(nullptr, i, &dm, 0); ++i) {
        if (dm.dmPelsWidth == cur.dmPelsWidth &&
            dm.dmPelsHeight == cur.dmPelsHeight &&
            dm.dmBitsPerPel == cur.dmBitsPerPel &&
            dm.dmDisplayFrequency > 0) {
            rates.push_back(dm.dmDisplayFrequency);
        }
    }

    std::sort(rates.begin(), rates.end());
    rates.erase(std::unique(rates.begin(), rates.end()), rates.end());
    out.supported_hz = std::move(rates);
    return true;
}

bool SetPrimaryDisplayRefreshRate(uint32_t hz, std::wstring& err) {
    DEVMODEW cur{};
    cur.dmSize = sizeof(cur);
    if (!EnumDisplaySettingsExW(nullptr, ENUM_CURRENT_SETTINGS, &cur, 0)) {
        err = L"Failed to read current display mode.";
        return false;
    }
    if (cur.dmDisplayFrequency == hz) {
        return true;
    }

    DEVMODEW target = cur;
    target.dmDisplayFrequency = hz;
    target.dmFields = DM_DISPLAYFREQUENCY | DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;

    LONG test = ChangeDisplaySettingsExW(nullptr, &target, nullptr, CDS_TEST, nullptr);
    if (test != DISP_CHANGE_SUCCESSFUL) {
        err = L"Refresh rate " + std::to_wstring(hz) + L" Hz is not supported at current resolution.";
        return false;
    }

    LONG apply = ChangeDisplaySettingsExW(nullptr, &target, nullptr, CDS_UPDATEREGISTRY, nullptr);
    if (apply != DISP_CHANGE_SUCCESSFUL) {
        err = L"ChangeDisplaySettingsExW failed with code " + std::to_wstring(apply);
        return false;
    }
    return true;
}

const wchar_t* WinPowerOverlayName(WinPowerOverlay mode) {
    switch (mode) {
        case WinPowerOverlay::BestEfficiency:  return L"Best Power Efficiency";
        case WinPowerOverlay::Balanced:        return L"Balanced";
        case WinPowerOverlay::BestPerformance: return L"Best Performance";
        default:                               return L"Unknown";
    }
}

bool ParseWinPowerOverlay(const std::wstring& text, WinPowerOverlay& out) {
    std::wstring s = ToLower(text);
    if (s == L"efficiency" || s == L"eco" || s == L"saver" || s == L"low") {
        out = WinPowerOverlay::BestEfficiency;
        return true;
    }
    if (s == L"balanced" || s == L"balance" || s == L"default" || s == L"normal") {
        out = WinPowerOverlay::Balanced;
        return true;
    }
    if (s == L"performance" || s == L"perf" || s == L"high" || s == L"max") {
        out = WinPowerOverlay::BestPerformance;
        return true;
    }
    return false;
}

bool GetWinPowerOverlay(WinPowerOverlay& out) {
    out = WinPowerOverlay::Unknown;
    HMODULE mod = LoadSystemDll(L"powrprof.dll");
    if (!mod) return false;

    bool ok = false;
    // Prefer Windows 11 native AC/DC user-configured power mode API (persists across AC/DC switches).
    const bool on_ac = IsCurrentlyOnAcPower();
    auto fn_win11 = reinterpret_cast<FnPowerGetUserMode>(
        GetProcAddress(mod, on_ac ? "PowerGetUserConfiguredACPowerMode" : "PowerGetUserConfiguredDCPowerMode"));
    if (fn_win11) {
        GUID g{};
        if (fn_win11(&g) == ERROR_SUCCESS) {
            out = GuidToWinPowerOverlay(g);
            ok = true;
        }
    }

    // Fallback for Windows 10 / older builds.
    if (!ok) {
        auto fn = reinterpret_cast<FnPowerGetActualOverlay>(
            GetProcAddress(mod, "PowerGetActualOverlayScheme"));
        if (fn) {
            GUID g{};
            if (fn(&g) == ERROR_SUCCESS) {
                out = GuidToWinPowerOverlay(g);
                ok = true;
            }
        }
    }
    FreeLibrary(mod);
    return ok;
}

bool SetWinPowerOverlay(WinPowerOverlay mode, std::wstring& err) {
    const GUID* guid = nullptr;
    switch (mode) {
        case WinPowerOverlay::BestEfficiency:  guid = &kGuidBestEfficiency; break;
        case WinPowerOverlay::Balanced:        guid = &kGuidBalanced; break;
        case WinPowerOverlay::BestPerformance: guid = &kGuidBestPerformance; break;
        default:
            err = L"Invalid Windows power overlay.";
            return false;
    }

    HMODULE mod = LoadSystemDll(L"powrprof.dll");
    if (!mod) {
        err = L"Failed to load powrprof.dll.";
        return false;
    }

    // Prefer Windows 11 native AC/DC user-configured power mode API (matches HP Entry.SyncWindowsPowerMode).
    const bool on_ac = IsCurrentlyOnAcPower();
    auto fn_get11 = reinterpret_cast<FnPowerGetUserMode>(
        GetProcAddress(mod, on_ac ? "PowerGetUserConfiguredACPowerMode" : "PowerGetUserConfiguredDCPowerMode"));
    auto fn_set11 = reinterpret_cast<FnPowerSetUserMode>(
        GetProcAddress(mod, on_ac ? "PowerSetUserConfiguredACPowerMode" : "PowerSetUserConfiguredDCPowerMode"));
    if (fn_set11) {
        GUID cur{};
        if (fn_get11 && fn_get11(&cur) == ERROR_SUCCESS && IsEqualGUID(cur, *guid)) {
            FreeLibrary(mod);
            return true;
        }
        DWORD rc11 = fn_set11(guid);
        if (rc11 == ERROR_SUCCESS) {
            FreeLibrary(mod);
            return true;
        }
    }

    // Fallback for Windows 10 / older builds.
    auto fn = reinterpret_cast<FnPowerSetActiveOverlay>(
        GetProcAddress(mod, "PowerSetActiveOverlayScheme"));
    if (!fn) {
        FreeLibrary(mod);
        err = L"Windows Power Mode API unavailable on this Windows version.";
        return false;
    }

    DWORD rc = fn(guid);
    FreeLibrary(mod);
    if (rc != ERROR_SUCCESS) {
        err = L"PowerSetActiveOverlayScheme failed (error " + std::to_wstring(rc) + L").";
        return false;
    }
    return true;
}

}  // namespace badomen
