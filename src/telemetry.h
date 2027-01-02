#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace badomen {

// Generic OS, display, power-mode, and NVIDIA NVML telemetry/controls.
// All functions work without Administrator privileges and across any OMEN/Victus model.

enum class WinPowerOverlay : uint8_t {
    BestEfficiency = 0,
    Balanced = 1,
    BestPerformance = 2,
    Unknown = 0xFF,
};

struct NvidiaTelemetry {
    bool available = false;
    bool sleeping = false;  // True when Hybrid/Optimus dGPU is in Runtime D3 sleep (not woken)
    std::wstring name;
    std::wstring driver_version;
    int temp_c = -1;
    int gpu_util_pct = -1;
    int mem_util_pct = -1;
    double power_watts = -1.0;
    double power_limit_watts = -1.0;
    int core_clock_mhz = -1;
    int mem_clock_mhz = -1;
    uint64_t vram_used_mb = 0;
    uint64_t vram_total_mb = 0;
};

enum class NvDevicePowerState : uint8_t {
    Unknown = 0,
    ActiveD0 = 1,
    SleepingD3 = 2,
    Disabled = 3,
};

// Pure helpers for NVIDIA PCI D0/D3 sleep detection (matches HP DeviceDriverHelper).
bool IsNvidiaPciHardwareId(const std::wstring& hwid);
NvDevicePowerState ClassifyDevicePowerState(uint32_t devnode_status, uint32_t problem_code, uint32_t device_power_state);

struct SystemTelemetry {
    double cpu_usage_pct = -1.0;
    int cpu_temp_c = -1;   // Driverless ACPI thermal zone max temp (deg C, -1 if unavailable)
    uint64_t ram_used_mb = 0;
    uint64_t ram_total_mb = 0;
    int ram_load_pct = 0;
    bool on_ac_power = true;
    int battery_pct = -1;  // -1 if no battery (desktop)
    bool battery_charging = false;
    NvidiaTelemetry nv{};
};

struct DisplayModeInfo {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t current_hz = 0;
    std::vector<uint32_t> supported_hz;  // sorted ascending at current resolution
};

// Dynamic NVIDIA NVML reader (loads nvml.dll at runtime if present).
// Checks Windows cfgmgr32 D0/D3 device power state before querying NVML so a sleeping
// Hybrid/Optimus dGPU is never woken up by background telemetry polling.
class NvmlMonitor {
public:
    NvmlMonitor();
    ~NvmlMonitor();

    NvmlMonitor(const NvmlMonitor&) = delete;
    NvmlMonitor& operator=(const NvmlMonitor&) = delete;

    bool Available() const { return ready_ || has_nv_pci_; }
    bool Poll(NvidiaTelemetry& out);

private:
    NvDevicePowerState QueryPowerState();
    bool FindNvidiaDevInst();
    bool EnsureNvmlInit();
    void ShutdownNvml();

    void* dll_ = nullptr;
    void* device_ = nullptr;
    bool ready_ = false;
    bool nvml_init_failed_ = false;
    uint64_t next_init_retry_ms_ = 0;

    void* fn_nvml_shutdown_ = nullptr;
    void* fn_nvml_temp_ = nullptr;
    void* fn_nvml_util_ = nullptr;
    void* fn_nvml_power_ = nullptr;
    void* fn_nvml_plim_ = nullptr;
    void* fn_nvml_clock_ = nullptr;
    void* fn_nvml_mem_ = nullptr;

    void* cfgmgr_dll_ = nullptr;
    void* fn_cm_status_ = nullptr;
    void* fn_cm_reg_prop_ = nullptr;
    uint32_t nv_devinst_ = 0;
    bool has_nv_pci_ = false;
    std::wstring cached_name_;
    std::wstring cached_driver_;
    double last_power_watts_ = -1.0;
};

// Stateful CPU usage sampler using GetSystemTimes().
class CpuUsageSampler {
public:
    CpuUsageSampler();
    double Sample();

private:
    uint64_t prev_idle_ = 0;
    uint64_t prev_kernel_ = 0;
    uint64_t prev_user_ = 0;
    bool has_prev_ = false;
};

// Driverless ACPI thermal zone reader via pdh.dll (\Thermal Zone Information(*)\High Precision Temperature).
// Works without Admin and on any Windows UI language via PdhAddEnglishCounterW.
class AcpiThermalMonitor {
public:
    AcpiThermalMonitor();
    ~AcpiThermalMonitor();

    AcpiThermalMonitor(const AcpiThermalMonitor&) = delete;
    AcpiThermalMonitor& operator=(const AcpiThermalMonitor&) = delete;

    bool Available() const { return ready_; }
    int SampleMaxTempC();

private:
    void* dll_ = nullptr;
    void* query_ = nullptr;
    void* counter_ = nullptr;
    void* fn_collect_ = nullptr;
    void* fn_get_arr_ = nullptr;
    void* fn_close_ = nullptr;
    std::vector<uint8_t> scratch_buf_;
    bool ready_ = false;
};

// Pure helper converting PDH Thermal Zone Kelvin / deci-Kelvin readings to Celsius (-1 if invalid).
int ConvertAcpiKelvinToCelsius(double raw_kelvin);

// Samples CPU, RAM, battery, ACPI CPU thermal zone, and (if available) NVIDIA GPU metrics.
SystemTelemetry PollSystemTelemetry(
    CpuUsageSampler& cpu,
    NvmlMonitor& nvml,
    AcpiThermalMonitor* acpi_thermal = nullptr);

// Primary display refresh rate queries & switching (ChangeDisplaySettingsExW).
bool QueryPrimaryDisplayMode(DisplayModeInfo& out);
bool SetPrimaryDisplayRefreshRate(uint32_t hz, std::wstring& err);

// Windows 10/11 Power Mode overlay (Best Efficiency / Balanced / Best Performance).
const wchar_t* WinPowerOverlayName(WinPowerOverlay mode);
bool ParseWinPowerOverlay(const std::wstring& text, WinPowerOverlay& out);
bool GetWinPowerOverlay(WinPowerOverlay& out);
bool SetWinPowerOverlay(WinPowerOverlay mode, std::wstring& err);

}  // namespace badomen
