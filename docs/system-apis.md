# Driverless OS, GPU, Display & Monitor APIs (No Admin Required)

All APIs documented in this file work with **standard user privileges**, require **zero custom kernel drivers**, and are dynamically loaded where optional so missing vendor DLLs degrade gracefully.

Reference implementation: [src/telemetry.h](../src/telemetry.h), [src/telemetry.cpp](../src/telemetry.cpp), [src/monitor_ddc.h](../src/monitor_ddc.h), [src/monitor_ddc.cpp](../src/monitor_ddc.cpp), [src/fan_curve.h](../src/fan_curve.h), [src/fan_curve.cpp](../src/fan_curve.cpp), [src/wmi_bios.cpp](../src/wmi_bios.cpp).

---

## 1. Driverless CPU Temperature via ACPI Thermal Zones (`pdh.dll`)

HP's BIOS WMI `0x20008 / 0x23` sensor table exposes chassis/skin IR, PCH, and VRM temperatures, **not** CPU die temperature. Reading MSRs directly requires a signed kernel driver (like WinRing0, which causes anti-cheat and Defender blocks). Instead, Windows exposes ACPI `_TMP` thermal zones via Performance Data Helper (`pdh.dll`) with zero drivers and zero Admin rights.

### Setup & Query

1. Dynamically `LoadLibraryW(L"pdh.dll")` and resolve:
   - `PdhOpenQueryW`
   - `PdhAddEnglishCounterW` (**critical**: always use the English-name function, not `PdhAddCounterW`, so wildcard paths work identically on non-English Windows installations such as Turkish, German, or Japanese)
   - `PdhCollectQueryData`
   - `PdhGetFormattedCounterArrayW`
   - `PdhCloseQuery`
2. Open a query and add the wildcard counter:
   - Primary: `\Thermal Zone Information(*)\High Precision Temperature`
   - Fallback: `\Thermal Zone Information(*)\Temperature`
3. On each poll, call `PdhCollectQueryData`, then call `PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, ...)` twice (first to get buffer size, second to read all instances).

### Unit Conversion & Validation

- `High Precision Temperature` is reported in **deci-Kelvin** (tenths of a Kelvin, e.g., `3544` = `354.4 K` = `81.25 C`).
- `Temperature` is reported in **whole Kelvin** (e.g., `345` = `71.85 C`).
- Conversion formula:
  ```c
  double c = (raw > 1000.0) ? (raw / 10.0 - 273.15) : (raw - 273.15);
  int temp_c = (int)lround(c);
  // Reject bogus/unwired ACPI dummy zones (e.g., 0 K or 273 K = 0 C):
  if (temp_c < 15 || temp_c > 115) return -1;
  ```
- Take the maximum valid Celsius value across all returned thermal zone instances (on HP OMEN 16 AMD Ryzen 9 8940HX, `\_TZ.TZ01` tracks CPU package temperature directly while `\_TZ.THRM` tracks a cooler secondary zone).
- **Fallback behavior**: Some laptop firmware omits or pins ACPI thermal zones to a constant dummy value. Always track whether a valid CPU sensor reading is present and warn the user if a fan curve falls back to GPU/chassis-only temperatures.

---

## 2. NVIDIA GPU Telemetry (`nvml.dll`)

Dynamically load `nvml.dll` (fallback `C:\Windows\System32\nvml.dll`) via `LoadLibraryW` / `GetProcAddress`. No CUDA SDK or static `.lib` is needed.

### Resolved C ABI Symbols

| Symbol | Fallback | Purpose |
| --- | --- | --- |
| `nvmlInit_v2` | `nvmlInit` | Initialize NVML library (`0` = success) |
| `nvmlShutdown` | - | Clean shutdown in destructor before `FreeLibrary` |
| `nvmlDeviceGetCount_v2` | `nvmlDeviceGetCount` | Number of NVIDIA GPUs |
| `nvmlDeviceGetHandleByIndex_v2` | `nvmlDeviceGetHandleByIndex` | Handle for GPU index `0` |
| `nvmlDeviceGetName` | - | ASCII GPU product name |
| `nvmlSystemGetDriverVersion` | - | ASCII NVIDIA driver version |
| `nvmlDeviceGetTemperature` | - | Sensor `0` (`NVML_TEMPERATURE_GPU`), degrees Celsius |
| `nvmlDeviceGetUtilizationRates` | - | `{ unsigned int gpu; unsigned int memory; }` (`0..100%`) |
| `nvmlDeviceGetPowerUsage` | - | Current power draw in milliwatts (`mW / 1000.0` = Watts) |
| `nvmlDeviceGetEnforcedPowerLimit` | - | Active TGP cap in milliwatts |
| `nvmlDeviceGetClockInfo` | - | `0` = Graphics clock (MHz), `2` = Memory clock (MHz) |
| `nvmlDeviceGetMemoryInfo` | - | `{ uint64 total; uint64 free; uint64 used; }` (bytes) |

### Zero-Wake Hybrid/Optimus dGPU Power Guard (`cfgmgr32.dll` + `setupapi.dll`)

Polling NVML unconditionally wakes a Runtime-D3 sleeping NVIDIA dGPU on Hybrid/Optimus laptops, burning 15-20 W at idle. Match HP's `DeviceDriverHelper.TryGetDevicePowerState` before calling `nvmlInit` or `nvmlDeviceGet*`:

1. Enumerate present display interfaces via `SetupDiGetClassDevsW(&GUID_DISPLAY_DEVICE_ARRIVAL, ..., DIGCF_DEVICEINTERFACE | DIGCF_PRESENT)` where `GUID_DISPLAY_DEVICE_ARRIVAL = {5B45201D-F2F2-4F3B-85BB-30FF1F953599}`.
2. Match `SPDRP_HARDWAREID` starting with `PCI\VEN_10DE` and cache its `DEVINST`.
3. Before every NVML query, call `CM_Get_DevNode_Status` and `CM_Get_DevNode_Registry_PropertyW(devinst, 31 /* CM_DRP_DEVICE_POWER_DATA */, ..., &cm_power_data, ...)`.
4. Only query NVML when `problem == 0` and `cm_power_data.PD_MostRecentPowerState == PowerDeviceD0`. When `PowerDeviceD3`, skip NVML completely and report `Sleeping (D3)`.

### Dynamic NVAPI Controls (`nvapi64.dll` via `nvapi_QueryInterface`)

Reference implementation: [src/nvapi_ctrl.h](../src/nvapi_ctrl.h), [src/nvapi_ctrl.cpp](../src/nvapi_ctrl.cpp).

Load `nvapi64.dll` lazily and resolve functions via `nvapi_QueryInterface(uint32_t id)` (no NVAPI SDK static `.lib` or HP `NvidiaApi.dll` / `NvidiaOC.exe` required):

| Interface ID | Function | Usage |
| --- | --- | --- |
| `0x0150E828` | `NvAPI_Initialize` | Initialize NVAPI |
| `0xD22BDD7E` | `NvAPI_Unload` | Clean unload on shutdown |
| `0xE5AC921F` | `NvAPI_EnumPhysicalGPUs` | Enumerate primary NVIDIA physical GPU handle |
| `0x6FF81213` | `NvAPI_GPU_GetPstates20` | Read P-State 0 (`pstateId=0`) Core (`domainId=0`) & Memory (`domainId=4`) offsets & min/max ranges in kHz (`sizeof = 0x1CF8`, `version = 0x21CF8`) |
| `0x0F4DAE6B` | `NvAPI_GPU_SetPstates20` | Write P-State 0 Core (`domainId=0`) & Memory (`domainId=4`) offsets in kHz (`offset_mhz * 1000`; requires Administrator) |
| `0x0694D52E` / `0xDAD9CFF8` | `NvAPI_DRS_CreateSession` / `DestroySession` | Open/close NVIDIA Driver Settings session |
| `0x375DBD6B` / `0xFCBC7E14` | `NvAPI_DRS_LoadSettings` / `SaveSettings` | Load/persist NVIDIA Control Panel global profile |
| `0xDA8466A0` | `NvAPI_DRS_GetBaseProfile` | Retrieve base global DRS profile handle |
| `0x73BF8338` / `0x577DD202` | `NvAPI_DRS_GetSetting` / `SetSetting` | Read/write setting ID `0x10835002` (`FRL_FPS_ID` Global Max Frame Rate, `0` = Off or `20..1000` FPS; `sizeof = 0x3020`, `version = 0x13020`, `u32CurrentValue` at offset `0x201C`) |

---

## 3. Windows Power Mode Sync (`powrprof.dll`)

OMEN Gaming Hub syncs thermal profiles with Windows 11's persistent per-AC/DC Power Mode setting (Windows Settings -> System -> Power & battery), falling back to the legacy overlay API on Windows 10.

- **DLL**: `powrprof.dll` (dynamically loaded)
- **Windows 11 Native AC/DC APIs (preferred, persists across AC/DC switches)**:
  - `DWORD WINAPI PowerGetUserConfiguredACPowerMode(GUID* PowerModeGuid)`
  - `DWORD WINAPI PowerGetUserConfiguredDCPowerMode(GUID* PowerModeGuid)`
  - `DWORD WINAPI PowerSetUserConfiguredACPowerMode(const GUID* PowerModeGuid)`
  - `DWORD WINAPI PowerSetUserConfiguredDCPowerMode(const GUID* PowerModeGuid)`
- **Windows 10 / Legacy Fallback**:
  - `DWORD WINAPI PowerGetActualOverlayScheme(GUID* ActualOverlayGuid)`
  - `DWORD WINAPI PowerSetActiveOverlayScheme(const GUID* OverlaySchemeGuid)`

### Overlay GUID Constants

| Windows Power Mode | GUID | Paired OMEN Profile(s) |
| --- | --- | --- |
| **Best Power Efficiency** | `{961cc777-2547-4f9d-8174-7d86181b8a7a}` | Eco, Cool, Quiet |
| **Balanced** | `{00000000-0000-0000-0000-000000000000}` | Balanced |
| **Best Performance** | `{ded574b5-45a0-4f42-8737-46345c09c238}` | Performance, Unleashed |

---

## 4. Display Refresh Rate Switching & Power/Hot-Plug Events

### Enumerating and Switching Primary Display Hz

1. Query current settings with `EnumDisplaySettingsExW(nullptr, ENUM_CURRENT_SETTINGS, &cur, 0)`.
2. Enumerate `i = 0, 1, ...` via `EnumDisplaySettingsExW(nullptr, i, &dm, 0)` and collect every unique `dmDisplayFrequency` matching the current `dmPelsWidth`, `dmPelsHeight`, and `dmBitsPerPel`.
3. To switch refresh rates cleanly:
   - Copy `cur` to `target`, set `target.dmDisplayFrequency = hz`, and set `target.dmFields = DM_DISPLAYFREQUENCY | DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL`.
   - Validate first with `ChangeDisplaySettingsExW(nullptr, &target, nullptr, CDS_TEST, nullptr)`.
   - Apply with `ChangeDisplaySettingsExW(nullptr, &target, nullptr, CDS_UPDATEREGISTRY, nullptr)`.

### Key Window Messages for Laptop Automation

- `WM_POWERBROADCAST` with `PBT_APMPOWERSTATUSCHANGE`: Instant notification when AC adapter is plugged or unplugged (query `GetSystemPowerStatus` -> `ACLineStatus`). Ideal for Auto-Hz and Auto-Eco switching without polling.
- `WM_POWERBROADCAST` with `PBT_APMRESUMEAUTOMATIC`: Fires when the laptop wakes from sleep/modern standby; re-apply thermal profile, manual fan curve, and RGB animation state because the EC resets volatile overrides during sleep.
- `WM_DISPLAYCHANGE`: Fires when an external monitor is connected/disconnected or resolution/Hz changes; refresh display mode lists and DDC/CI external monitor caches.

---

## 5. External Monitor DDC/CI (`dxva2.dll`)

Standard VESA MCCS commands over DDC/CI work on both HP OMEN external monitors and any generic DDC/CI display without Admin privileges or vendor USB drivers.

### Dynamic Function Table (`dxva2.dll`)

- `GetNumberOfPhysicalMonitorsFromHMONITOR`
- `GetPhysicalMonitorsFromHMONITOR`
- `DestroyPhysicalMonitors`
- `GetMonitorBrightness` / `SetMonitorBrightness`
- `GetMonitorContrast` / `SetMonitorContrast`
- `GetVCPFeatureAndVCPFeatureReply` / `SetVCPFeature`

### Skipping Internal Laptop Panels

Enumerate all `HMONITOR` handles via `EnumDisplayMonitors`, open each `PHYSICAL_MONITOR`, and probe brightness (`GetMonitorBrightness` or `GetVCPFeatureAndVCPFeatureReply(h, 0x10, ...)`). Internal laptop eDP panels do not answer DDC/CI and fail this check, leaving only DDC/CI-capable external monitors.

### Standard MCCS VCP Feature Codes

| VCP Code | Feature | Values |
| --- | --- | --- |
| `0x10` | Luminance / Brightness | `0..100` (or scaled to `min..max` from `GetMonitorBrightness`) |
| `0x12` | Contrast | `0..100` (or scaled to `min..max` from `GetMonitorContrast`) |
| `0x14` | Select Color Preset | `0x01` = sRGB, `0x04` = 5000K, `0x05` = Warm (6500K), `0x06` = Neutral (7500K), `0x08` = Cool (9300K), `0x0B` = User |
| `0x60` | Input Source Select | `0x01` = VGA 1, `0x03` = DVI 1, `0x0F` = DisplayPort 1, `0x10` = DisplayPort 2, `0x11` = HDMI 1, `0x12` = HDMI 2, `0x1B` = USB-C |

---

## 6. System Inventory (`root\cimv2`) & Core OS Telemetry

### Non-Admin `root\cimv2` WQL Queries

| Data | WQL Query |
| --- | --- |
| Model & SKU | `SELECT Manufacturer, Model, SystemSKUNumber FROM Win32_ComputerSystem` |
| Motherboard ID | `SELECT Product FROM Win32_BaseBoard` (used for forced-V0 board detection) |
| BIOS Version | `SELECT SMBIOSBIOSVersion FROM Win32_BIOS` |
| OS Info | `SELECT Caption, BuildNumber FROM Win32_OperatingSystem` |
| CPU Specs | `SELECT Name, NumberOfCores, NumberOfLogicalProcessors, MaxClockSpeed, L2CacheSize, L3CacheSize FROM Win32_Processor` |
| GPU Adapters | `SELECT Name, DriverVersion, AdapterRAM FROM Win32_VideoController` |
| RAM DIMMs | `SELECT DeviceLocator, Capacity, ConfiguredClockSpeed, Speed, Manufacturer, PartNumber, SMBIOSMemoryType FROM Win32_PhysicalMemory` |
| Storage Drives | `SELECT Model, Size, InterfaceType FROM Win32_DiskDrive` |

SMBIOS `SMBIOSMemoryType` codes: `20`=DDR, `21`=DDR2, `24`=DDR3, `26`=DDR4, `30`=LPDDR4, `34`=DDR5, `35`=LPDDR5.

### Real-Time CPU / RAM / Battery / Memory Footprint

- **CPU Usage %**: Differential `GetSystemTimes(&idle, &kernel, &user)` (`kernel` includes `idle`, so `busy = (dk + du) - di`).
- **RAM Usage**: `GlobalMemoryStatusEx(&mem)`.
- **Battery / AC**: `GetSystemPowerStatus(&pwr)`.
- **Process RAM matching Windows Task Manager**: `GetProcessMemoryInfo` with `PROCESS_MEMORY_COUNTERS_EX2.PrivateWorkingSetSize` (available on Windows 10/11).

---

## 7. Recommended Software Fan Curve Control Algorithm

Because HP BIOS WMI `0x20008 / 0x2E` only accepts discrete target fan levels (not a curve uploaded to EC flash), custom fan curves run as a lightweight host control loop:

1. **Sensor Fusion**: Pick the maximum valid reading (`15..115 C`) across:
   - CPU temperature (ACPI thermal zone via `pdh.dll`)
   - NVIDIA GPU temperature (`nvml.dll`)
   - BIOS IR / skin (`0x23` ID `0`), VRM (`ID 3`), and PCH (`ID 2`)
2. **Piecewise Linear Interpolation**: Maintain 5 monotonic `(temp_c, fan_pct)` points (`30..95 C`, minimum `4 C` spacing between adjacent points, non-decreasing percentages).
3. **Hard Thermal Safety Floors** (always override user curve):
   - `temp_c >= 86 C`: clamp target fan speed to **at least `75%`**.
   - `temp_c >= 92 C`: force **`100%`** immediately, bypassing hysteresis.
4. **Hysteresis & Ramp-Down Damping**:
   - Ramp **up** immediately whenever target increases by `>= 2%` (or hits `100%`).
   - Ramp **down** only after temperature drops at least `2 C` below the last trigger temperature (or raw delta `>= 6%`), stepping down by at most `8%` per tick to prevent audible fan hunting.
5. **EC Watchdog & Clean Exit**:
   - Map final percentage through the laptop's BIOS fan table (`0x20008 / 0x2F`) and send via `0x20008 / 0x2E`.
   - Re-send at least every **25 seconds** even if the target did not change so the EC's ~120s watchdog does not reset fans to BIOS Auto.
   - Always call `SetFanAuto(...)` on normal app exit, `WM_ENDSESSION`, or user disable.
