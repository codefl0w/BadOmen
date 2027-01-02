#include "config.h"
#include "hid_lighting.h"
#include "hub_control.h"
#include "monitor_ddc.h"
#include "nvapi_ctrl.h"
#include "omen_hw.h"
#include "optimizer.h"
#include "rgb_anim.h"
#include "telemetry.h"
#include "version.h"
#include "wmi_bios.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cwctype>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace badomen;

std::atomic<bool> g_stop_requested{false};

BOOL WINAPI ConsoleCtrlHandler(DWORD ctrl_type) {
    if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT || ctrl_type == CTRL_CLOSE_EVENT) {
        g_stop_requested.store(true);
        return TRUE;
    }
    return FALSE;
}

std::wstring ToLower(std::wstring s) {
    for (wchar_t& ch : s) {
        ch = static_cast<wchar_t>(towlower(ch));
    }
    return s;
}

void PrintUsage() {
    std::wcout
        << L"BadOmen - Generic native HP OMEN & Victus hardware controller\n"
        << L"Direct root\\wmi (hpqBIntM / hpqBEvnt), USB HID LampArray, NVML & Win32 APIs.\n\n"
        << L"Usage:\n"
        << L"  badomen info                                  System, display, power, NVML, HID (no admin)\n"
        << L"  badomen status                                Full live hardware status (admin)\n"
        << L"  badomen probe                                 Probe all OMEN/Victus BIOS & HID capabilities\n"
        << L"  badomen sensors                               Live CPU/RAM/GPU/BIOS sensors & fan RPMs\n\n"
        << L"  badomen perf set <mode> [--no-win-sync]       Modes: eco | cool | quiet | balanced | performance | unleashed\n"
        << L"  badomen perf raw <hex> [bios_fan:0|1]         Send raw thermal policy byte (e.g. 0x31)\n"
        << L"  badomen fan get                               Read live fan RPMs, max fan & BIOS fan table\n"
        << L"  badomen fan auto [profile]                    Return fans to BIOS automatic control\n"
        << L"  badomen fan max <on|off>                      Toggle Max Fan mode\n"
        << L"  badomen fan set <0-100> [--keepalive]         Set fan speed % via BIOS fan table\n"
        << L"  badomen fan rpm <f1> [f2] [f3]                Set explicit fan RPMs (e.g. 3200 3000)\n"
        << L"  badomen fan dt get | set <p0|skip> [p1..p6]   Desktop 7-slot per-fan duty (0x20008/0x32)\n"
        << L"  badomen fan curve list|select|rename|export|import  Manage & share 4 fan curve profiles\n\n"
        << L"  badomen gpu get                               Read current & supported BIOS GPU MUX modes\n"
        << L"  badomen gpu set <mode> [--force] [--no-reboot-flag]\n"
        << L"                                                Modes: hybrid | discrete | uma | optimus\n"
        << L"  badomen gpu fps get | set <0|20-1000>         NVIDIA global Max Frame Rate via NVAPI DRS\n"
        << L"  badomen gpu oc get | set <core> <mem> | reset NVIDIA P0 Core/Mem clock offset MHz (admin)\n"
        << L"  badomen gpupower get                          Read GPU cTGP, Dynamic Boost (PPAB), D-state\n"
        << L"  badomen gpupower set <min|med|max>            Apply GPU power preset\n"
        << L"  badomen gpupower set <ctgp:0|1> <ppab:0|1> <dstate:1-5>\n\n"
        << L"  badomen rgb get                               Read backlight & WMI RGB zone colors\n"
        << L"  badomen rgb set <#RRGGBB>                     Set all zones (or 1-zone Victus / LampArray)\n"
        << L"  badomen rgb set <z0> <z1> <z2> <z3>           Set Right, Center, Left, WASD hex colors\n"
        << L"  badomen rgb zone <zone> <#RRGGBB>             Zone: 0|right, 1|center, 2|left, 3|wasd\n"
        << L"  badomen rgb on [0-100] | off | brightness <0-100>\n"
        << L"  badomen rgb idle <on|off>                     Toggle BIOS backlight idle timeout\n"
        << L"  badomen rgb preset <name>                     Presets: omen|red|cyan|white|cyber|vapor|matrix|off\n"
        << L"  badomen rgb anim <effect> [--speed 1-100] [--reverse] [--fps 5-30] [--color #RRGGBB]\n"
        << L"                                                Effects: wave|breathe|cycle|scanner|fire|cyber|starlight|thermal\n\n"
        << L"  badomen hid list                              List USB HID LampArray & vendor RGB devices\n"
        << L"  badomen hid set <#RRGGBB> [intensity:0-255]   Set USB HID LampArray solid color (no admin)\n"
        << L"  badomen display get | set <hz>                Query or change display refresh rate (no admin)\n"
        << L"  badomen monitor list                          List DDC/CI external monitors (no admin)\n"
        << L"  badomen monitor brightness|contrast <idx> <0-100>  Set external monitor brightness/contrast\n"
        << L"  badomen monitor input <idx> <dp1|dp2|hdmi1|hdmi2|usbc>\n"
        << L"  badomen monitor preset <idx> <srgb|warm|neutral|cool|user>\n"
        << L"  badomen powerlimit set <pl1> <pl2> [pl4] [icc] Set BIOS CPU PL1/PL2/PL4 (W) & IccMax (A) (admin)\n"
        << L"  badomen powerlimit reset                      Reload stock BIOS power limits (admin)\n"
        << L"  badomen llc get | set <level|default>         BIOS CPU Load-Line Calibration (0x36/0x37) (admin)\n"
        << L"  badomen xmp                                   BIOS Memory XMP certification & speeds (0x18) (admin)\n"
        << L"  badomen cleancreek [status|start|stop] [--profile <mode>]  CleanCreek reverse-fan dust cleaning (admin)\n"
        << L"  badomen optimize scan [cats...]               Scan junk/cache categories (wintemp|winlogs|hpjunk|browsers|launchers|shaders|recycle)\n"
        << L"  badomen optimize clean [default|all|cats...]  Clean selected temp & cache categories\n"
        << L"  badomen optimize ram                          Purge standby list & trim idle processes\n"
        << L"  badomen power get | set <efficiency|balanced|performance>  Windows Power Mode (no admin)\n"
        << L"  badomen hub status | disable | enable         Inspect or cleanly disable/restore official OMEN Hub\n"
        << L"  badomen watch [--launch-gui]                  Watch OMEN Key / Fn+P / Fn+F4 BIOS events\n";
}

bool ParseZoneIndex(const std::wstring& arg, size_t& out) {
    std::wstring s = ToLower(arg);
    if (s == L"0" || s == L"z0" || s == L"right" || s == L"numpad") { out = 0; return true; }
    if (s == L"1" || s == L"z1" || s == L"center" || s == L"middle" || s == L"mid") { out = 1; return true; }
    if (s == L"2" || s == L"z2" || s == L"left") { out = 2; return true; }
    if (s == L"3" || s == L"z3" || s == L"wasd") { out = 3; return true; }
    return false;
}

bool ParseUIntRange(const std::wstring& arg, uint32_t min_v, uint32_t max_v, uint32_t& out, int base = 10) {
    if (arg.empty() || std::iswspace(arg[0]) || arg[0] == L'-' || arg[0] == L'+') return false;
    wchar_t* end = nullptr;
    errno = 0;
    unsigned long v = wcstoul(arg.c_str(), &end, base);
    if (errno == ERANGE || !end || end == arg.c_str() || *end != L'\0' || v < min_v || v > max_v) return false;
    out = static_cast<uint32_t>(v);
    return true;
}

bool ParseIntRange(const std::wstring& arg, int min_v, int max_v, int& out, int base = 10) {
    if (arg.empty() || std::iswspace(arg[0])) return false;
    wchar_t* end = nullptr;
    errno = 0;
    long v = wcstol(arg.c_str(), &end, base);
    if (errno == ERANGE || !end || end == arg.c_str() || *end != L'\0' || v < min_v || v > max_v) return false;
    out = static_cast<int>(v);
    return true;
}

bool ParseOnOff(const std::wstring& arg, bool& out) {
    std::wstring s = ToLower(arg);
    if (s == L"on" || s == L"1" || s == L"true" || s == L"enable") { out = true; return true; }
    if (s == L"off" || s == L"0" || s == L"false" || s == L"disable") { out = false; return true; }
    return false;
}

bool ConnectBiosOrExplain(HpWmiBios& bios) {
    std::wstring err;
    HRESULT hr = bios.Connect(err);
    if (SUCCEEDED(hr)) return true;
    std::wcerr << L"Error: " << err << L"\n";
    if (hr == static_cast<HRESULT>(0x80041003L) || hr == E_ACCESSDENIED || !IsProcessElevated()) {
        std::wcerr << L"Hint: HP's root\\wmi BIOS interface requires an elevated (Administrator) terminal.\n";
    }
    return false;
}

void PrintSystemInfo(const SystemInfo& sys) {
    std::wcout << L"System:\n";
    std::wcout << L"  Model      : " << sys.manufacturer << L" " << sys.model << L"\n";
    if (!sys.sku.empty()) std::wcout << L"  SKU        : " << sys.sku << L"\n";
    std::wcout << L"  BaseBoard  : " << sys.baseboard_product << L"\n";
    std::wcout << L"  BIOS       : " << sys.bios_version << L"\n";
    if (!sys.cpu_name.empty()) {
        std::wcout << L"  CPU        : " << sys.cpu_name << L" (" << sys.cpu_cores << L"C/"
                   << sys.cpu_threads << L"T)\n";
    }
    if (!sys.memory_modules.empty()) {
        uint64_t total_gb = 0;
        for (const auto& m : sys.memory_modules) total_gb += m.capacity_mb / 1024;
        std::wcout << L"  Memory     : " << total_gb << L" GB " << sys.memory_modules[0].memory_type
                   << L" @ " << sys.memory_modules[0].speed_mhz << L" MT/s ("
                   << sys.memory_modules.size() << L" DIMMs)\n";
    }
    for (size_t i = 0; i < sys.gpus.size(); ++i) {
        std::wcout << L"  GPU " << i << L"      : " << sys.gpus[i] << L"\n";
    }
    for (size_t i = 0; i < sys.storage_drives.size(); ++i) {
        std::wcout << L"  Storage " << i << L"  : " << sys.storage_drives[i].model
                   << L" (" << sys.storage_drives[i].size_gb << L" GB)\n";
    }
    std::wcout << L"  Elevated   : " << (IsProcessElevated() ? L"Yes (Administrator)" : L"No (non-admin)") << L"\n";

    DisplayModeInfo disp{};
    if (QueryPrimaryDisplayMode(disp)) {
        std::wcout << L"  Display    : " << disp.width << L"x" << disp.height << L" @ "
                   << disp.current_hz << L" Hz (supported:";
        for (uint32_t hz : disp.supported_hz) std::wcout << L" " << hz << L"Hz";
        std::wcout << L")\n";
    }

    WinPowerOverlay ov = WinPowerOverlay::Unknown;
    if (GetWinPowerOverlay(ov)) {
        std::wcout << L"  Win Power  : " << WinPowerOverlayName(ov) << L"\n";
    }
}

void PrintTelemetryBlock(const SystemTelemetry& tel) {
    std::wcout << L"OS / GPU Telemetry:\n";
    if (tel.cpu_usage_pct >= 0.0) {
        std::wcout << L"  CPU Usage  : " << std::fixed << std::setprecision(1) << tel.cpu_usage_pct << L"%\n";
    }
    if (tel.cpu_temp_c > 0) {
        std::wcout << L"  CPU Temp   : " << tel.cpu_temp_c << L" C (ACPI Thermal Zone)\n";
    }
    std::wcout << L"  RAM        : " << tel.ram_used_mb << L" / " << tel.ram_total_mb
               << L" MB (" << tel.ram_load_pct << L"%)\n";
    if (tel.battery_pct >= 0) {
        std::wcout << L"  Battery    : " << tel.battery_pct << L"% ("
                   << (tel.on_ac_power ? (tel.battery_charging ? L"AC Charging" : L"AC Plugged") : L"Battery")
                   << L")\n";
    }
    if (tel.nv.available) {
        std::wcout << L"  NVIDIA GPU : " << tel.nv.name << L"\n";
        std::wcout << L"    Temp     : " << tel.nv.temp_c << L" C\n";
        if (tel.nv.gpu_util_pct >= 0) {
            std::wcout << L"    Load     : " << tel.nv.gpu_util_pct << L"% (Mem " << tel.nv.mem_util_pct << L"%)\n";
        }
        if (tel.nv.power_watts >= 0.0) {
            std::wcout << L"    Power    : " << std::fixed << std::setprecision(1) << tel.nv.power_watts << L" W\n";
        }
        if (tel.nv.vram_total_mb > 0) {
            std::wcout << L"    VRAM     : " << tel.nv.vram_used_mb << L" / " << tel.nv.vram_total_mb << L" MB\n";
        }
    } else if (tel.nv.sleeping) {
        std::wcout << L"  NVIDIA GPU : " << (tel.nv.name.empty() ? L"NVIDIA dGPU" : tel.nv.name)
                   << L" (Sleeping D3 - not woken)\n";
    }
}

void PrintHidDevices(const std::vector<HidLightingDevice>& devs) {
    std::wcout << L"HID RGB / LampArray Devices (" << devs.size() << L"):\n";
    if (devs.empty()) {
        std::wcout << L"  (none detected)\n";
        return;
    }
    for (size_t i = 0; i < devs.size(); ++i) {
        const auto& d = devs[i];
        std::wcout << L"  [" << i << L"] VID_0x" << std::hex << std::uppercase
                   << std::setw(4) << std::setfill(L'0') << d.vid
                   << L" PID_0x" << std::setw(4) << d.pid
                   << L" UsagePage=0x" << d.usage_page << std::dec << std::setfill(L' ');
        if (d.is_lamp_array) {
            std::wcout << L" [LampArray, " << d.lamp_count << L" lamps]";
        }
        if (d.is_virtual_vhf) {
            std::wcout << L" (Virtual VHF)";
        }
        if (!d.product.empty()) {
            std::wcout << L" \"" << d.product << L"\"";
        }
        std::wcout << L"\n";
    }
}

void PrintRgbState(const FourZoneColors& colors, const BacklightState& bl, uint8_t zones) {
    uint8_t n = (zones == 1) ? 1 : 4;
    std::wcout << L"Keyboard Lighting (" << static_cast<int>(n) << L"-Zone WMI RGB):\n";
    std::wcout << L"  Backlight  : " << (bl.enabled ? L"ON" : L"OFF")
               << L" (brightness " << static_cast<int>(bl.brightness)
               << L"%, raw 0x" << std::hex << std::uppercase
               << static_cast<int>(bl.raw_byte) << std::dec << L")\n";
    if (n == 1) {
        std::wcout << L"  Zone 0 (All Keys) : " << FormatHexColor(colors.zones[0]) << L"\n";
    } else {
        for (size_t i = 0; i < 4; ++i) {
            std::wcout << L"  Zone " << i << L" (" << ZoneDisplayName(i) << L") : "
                       << FormatHexColor(colors.zones[i]) << L"\n";
        }
    }
}

void PrintBiosSensorsAndPower(OmenHardware& hw) {
    std::wstring err;
    std::vector<uint32_t> rpms;
    if (hw.GetFanSpeeds(rpms, err) && !rpms.empty()) {
        std::wcout << L"BIOS Fans:\n";
        for (size_t i = 0; i < rpms.size(); ++i) {
            std::wcout << L"  Fan " << (i + 1) << L"      : " << rpms[i] << L" RPM\n";
        }
        bool max_on = false;
        if (hw.GetMaxFan(max_on, err)) {
            std::wcout << L"  Max Fan    : " << (max_on ? L"ON" : L"OFF") << L"\n";
        }
    }

    BiosSensors s = hw.GetBiosSensors();
    if (s.ir_temp_c >= 0 || s.ambient_temp_c >= 0 || s.pch_temp_c >= 0 ||
        s.vrm_temp_c >= 0 || s.nb_ambient_temp_c >= 0) {
        std::wcout << L"BIOS Temp Sensors:\n";
        if (s.ir_temp_c >= 0)         std::wcout << L"  IR / Skin  : " << s.ir_temp_c << L" C\n";
        if (s.ambient_temp_c >= 0)    std::wcout << L"  Board/Amb  : " << s.ambient_temp_c << L" C\n";
        if (s.pch_temp_c >= 0)        std::wcout << L"  PCH        : " << s.pch_temp_c << L" C\n";
        if (s.vrm_temp_c >= 0)        std::wcout << L"  VRM        : " << s.vrm_temp_c << L" C\n";
        if (s.nb_ambient_temp_c >= 0) std::wcout << L"  NB Ambient : " << s.nb_ambient_temp_c << L" C\n";
    }

    PowerDiagnostics p = hw.GetPowerDiagnostics();
    if (p.has_adapter || p.has_usbc || p.has_power_data || p.has_protection || p.has_throttling) {
        std::wcout << L"BIOS Power Diagnostics:\n";
        if (p.has_adapter) {
            std::wcout << L"  AC Adapter : " << p.adapter_watts << L" W ("
                       << SmartAdapterStatusName(p.adapter_status) << L")"
                       << (p.low_wattage_adapter ? L" [LOW WATTAGE]" : L"") << L"\n";
        }
        if (p.has_usbc)       std::wcout << L"  USB-C      : " << UsbTypeCScenarioName(p.usbc_scenario) << L"\n";
        if (p.has_power_data) std::wcout << L"  PL4 / TDP  : " << static_cast<int>(p.pl4_watts)
                                         << L" W / Concurrent TDP " << static_cast<int>(p.concurrent_tdp) << L" W\n";
        if (p.has_protection) std::wcout << L"  Protection : OCP=" << (p.ocp_active ? L"YES" : L"no")
                                         << L", OTP=" << (p.otp_active ? L"YES" : L"no") << L"\n";
        if (p.has_throttling) std::wcout << L"  Throttling : " << (p.thermal_throttling ? L"ACTIVE" : L"None") << L"\n";
    }
}

int CmdInfoOrStatus(bool require_bios) {
    SystemInfo sys;
    std::wstring err;
    if (QuerySystemInfo(sys, err)) {
        PrintSystemInfo(sys);
    } else {
        std::wcerr << L"Warning: " << err << L"\n";
    }

    CpuUsageSampler cpu;
    AcpiThermalMonitor acpi_temp;
    Sleep(120);
    NvmlMonitor nvml;
    SystemTelemetry tel = PollSystemTelemetry(cpu, nvml, &acpi_temp);
    std::wcout << L"\n";
    PrintTelemetryBlock(tel);

    auto hid_devs = EnumerateHidLightingDevices();
    if (!hid_devs.empty()) {
        std::wcout << L"\n";
        PrintHidDevices(hid_devs);
    }

    HpWmiBios bios;
    HRESULT hr = bios.Connect(err);
    if (FAILED(hr)) {
        if (require_bios) {
            std::wcerr << L"\nError: " << err << L"\n";
            if (!IsProcessElevated()) {
                std::wcerr << L"Hint: Re-run this command from an Administrator PowerShell/CMD.\n";
            }
            return 1;
        }
        std::wcout << L"\nBIOS WMI   : Unavailable (" << err << L")\n";
        return 0;
    }

    OmenHardware hw(bios);
    OmenCapabilities caps{};
    hw.ProbeCapabilities(caps, sys.baseboard_product, sys.is_desktop);

    std::wcout << L"\nBIOS WMI (" << bios.InstancePath() << L"):\n";
    std::wcout << L"  Chassis    : " << (caps.is_desktop ? L"Desktop" : L"Laptop") << L"\n";
    std::wcout << L"  Thermal Ver: " << ThermalPolicyVersionName(caps.design.thermal_policy_version) << L"\n";
    if (caps.design.shipping_adapter_watts > 0) {
        std::wcout << L"  Design PSU : " << caps.design.shipping_adapter_watts << L" W\n";
    }
    std::wcout << L"  SW Fan Ctrl: " << (caps.sw_fan_control_supported ? L"Supported" : L"No") << L"\n";
    std::wcout << L"  Extreme/Unl: " << (caps.design.extreme_mode_supported ? L"Supported" : L"No") << L"\n";

    std::wstring werr;
    if (caps.gpu_switcher_supported) {
        std::wcout << L"\nGPU Switcher:\n";
        std::wcout << L"  Supported  : " << FormatGpuSupportMask(caps.gpu_support_mask)
                   << (caps.gpu_switcher_legacy ? L" (legacy)" : L"") << L"\n";
        GpuMode gpu_mode = GpuMode::Unknown;
        bool no_reboot = false;
        if (hw.GetGpuMode(gpu_mode, no_reboot, werr)) {
            std::wcout << L"  Current    : " << GpuModeDescription(gpu_mode) << L"\n";
        }
    }

    if (caps.gpu_power_supported) {
        GpuPowerState gp{};
        if (hw.GetGpuPower(gp, werr)) {
            std::wcout << L"GPU Power:\n";
            std::wcout << L"  cTGP=" << (gp.ctgp ? L"ON" : L"OFF")
                       << L", Dynamic Boost (PPAB)=" << (gp.ppab ? L"ON" : L"OFF")
                       << L", D-State=D" << static_cast<int>(gp.dstate)
                       << L", GPS=" << static_cast<int>(gp.gps) << L"\n";
        }
    }

    std::wcout << L"\n";
    PrintBiosSensorsAndPower(hw);

    std::wcout << L"\nKeyboard Type: " << KeyboardLightingTypeName(caps.kb_type) << L"\n";
    if (caps.wmi_rgb_zone_count > 0 || caps.wmi_backlight_supported) {
        FourZoneColors colors{};
        BacklightState bl{};
        bool gc = hw.GetFourZoneColors(colors, werr);
        bool gb = hw.GetBacklight(bl, werr);
        if (gc && gb) {
            PrintRgbState(colors, bl, caps.wmi_rgb_zone_count);
        } else if (gb) {
            std::wcout << L"  Backlight  : " << (bl.enabled ? L"ON" : L"OFF")
                       << L" (" << static_cast<int>(bl.brightness) << L"%)\n";
        }
    }
    return 0;
}

int CmdProbe() {
    SystemInfo sys;
    std::wstring err;
    QuerySystemInfo(sys, err);
    PrintSystemInfo(sys);

    std::wcout << L"\n";
    PrintHidDevices(EnumerateHidLightingDevices());

    std::vector<BiosSettingItem> inst_settings;
    if (QueryInstrumentedBiosSettings(inst_settings, err)) {
        std::wcout << L"\nroot\\hp\\instrumentedBIOS: " << inst_settings.size() << L" settings exposed.\n";
        for (size_t i = 0; i < std::min<size_t>(inst_settings.size(), 15); ++i) {
            std::wcout << L"  " << inst_settings[i].name << L" = " << inst_settings[i].value
                       << (inst_settings[i].read_only ? L" [RO]" : L" [RW]") << L"\n";
        }
    } else {
        std::wcout << L"\nroot\\hp\\instrumentedBIOS: " << err << L"\n";
    }

    HpWmiBios bios;
    if (!ConnectBiosOrExplain(bios)) return 1;

    OmenHardware hw(bios);
    OmenCapabilities caps{};
    hw.ProbeCapabilities(caps, sys.baseboard_product, sys.is_desktop);

    std::wcout << L"\n=== HP BIOS WMI Capability Probe (" << bios.InstancePath() << L") ===\n";
    std::wcout << L"Chassis      : " << (caps.is_desktop ? L"Desktop" : L"Laptop")
               << (caps.desktop_sw_fan_supported ? L" (Desktop 0x32 SW Fan)" : L"") << L"\n";
    std::wcout << L"SystemDesignData (0x20008/0x28): " << (caps.design.valid ? L"OK" : L"Unsupported") << L"\n";
    if (caps.design.valid) {
        std::wcout << L"  Raw[0..15] : ";
        for (size_t i = 0; i < std::min<size_t>(16, caps.design.raw.size()); ++i) {
            std::wcout << static_cast<int>(caps.design.raw[i]) << L" ";
        }
        std::wcout << L"\n";
        std::wcout << L"  Design PSU : " << caps.design.shipping_adapter_watts << L" W\n";
        std::wcout << L"  ThermalVer : " << ThermalPolicyVersionName(caps.design.thermal_policy_version) << L"\n";
        std::wcout << L"  SW Fan     : " << (caps.design.sw_fan_control_supported ? L"Yes" : L"No") << L"\n";
        std::wcout << L"  Extreme    : " << (caps.design.extreme_mode_supported ? L"Yes" : L"No")
                   << L" (Unlocked: " << (caps.design.extreme_mode_unlocked ? L"Yes" : L"No") << L")\n";
        if (caps.design.default_concurrent_tdp > 0) {
            std::wcout << L"  Base TPP   : " << static_cast<int>(caps.design.default_concurrent_tdp) << L" W\n";
        }
        if (caps.design.load_line_levels > 0) {
            std::wcout << L"  Load-Line  : " << static_cast<int>(caps.design.load_line_levels)
                       << L" levels (default " << static_cast<int>(caps.design.default_load_line) << L")\n";
        }
        if (caps.design.bios_defined_oc_supported) {
            std::wcout << L"  BIOS OC    : Supported (AMD PBO / BIOS OC flag)\n";
        }
    }

    std::wcout << L"GPU Switcher : " << (caps.gpu_switcher_supported ? FormatGpuSupportMask(caps.gpu_support_mask) : L"Unsupported")
               << (caps.gpu_switcher_legacy ? L" [legacy]" : L"") << L"\n";
    std::wcout << L"GPU Power    : " << (caps.gpu_power_supported ? L"Supported (0x20008/0x21..0x22)" : L"Unsupported") << L"\n";
    std::wcout << L"Fans         : count=" << static_cast<int>(caps.fan_count)
               << L", MaxFan=" << (caps.max_fan_supported ? L"Yes" : L"No")
               << L", CleanCreek=" << (caps.clean_creek_supported ? L"Yes" : L"No") << L"\n";
    if (!caps.fan_roles.empty()) {
        std::wcout << L"  Roles      :";
        for (FanRole r : caps.fan_roles) std::wcout << L" " << FanRoleName(r);
        std::wcout << L"\n";
    }
    if (caps.fan_table.valid()) {
        std::wcout << L"  Fan Table  : " << caps.fan_table.rows.size() << L" steps ("
                   << (static_cast<int>(caps.fan_table.MinFan0Level()) * 100) << L" - "
                   << (static_cast<int>(caps.fan_table.MaxFan0Level()) * 100) << L" RPM)\n";
    }
    std::wcout << L"Keyboard     : " << KeyboardLightingTypeName(caps.kb_type)
               << L" (WMI zones=" << static_cast<int>(caps.wmi_rgb_zone_count)
               << L", Backlight=" << (caps.wmi_backlight_supported ? L"Yes" : L"No") << L")\n";
    if (caps.load_line_supported) {
        std::wcout << L"Load-Line    : Level " << static_cast<int>(caps.current_load_line)
                   << L" / " << static_cast<int>(caps.design.load_line_levels)
                   << L" (default " << static_cast<int>(caps.design.default_load_line) << L")\n";
    }
    if (caps.memory_xmp.valid) {
        std::wcout << L"Memory XMP   : mode=" << static_cast<int>(caps.memory_xmp.mode_index)
                   << L", HP Certified=" << (caps.memory_xmp.hp_certified ? L"Yes" : L"No");
        if (!caps.memory_xmp.speeds_mhz.empty()) {
            std::wcout << L", Speeds:";
            for (uint16_t s : caps.memory_xmp.speeds_mhz) std::wcout << L" " << s << L"MHz";
        }
        std::wcout << L"\n";
    }
    std::wcout << L"\n";

    PrintBiosSensorsAndPower(hw);
    return 0;
}

int CmdSensors() {
    CpuUsageSampler cpu;
    AcpiThermalMonitor acpi_temp;
    Sleep(150);
    NvmlMonitor nvml;
    PrintTelemetryBlock(PollSystemTelemetry(cpu, nvml, &acpi_temp));

    HpWmiBios bios;
    std::wstring err;
    if (SUCCEEDED(bios.Connect(err))) {
        OmenHardware hw(bios);
        std::wcout << L"\n";
        PrintBiosSensorsAndPower(hw);
    } else {
        std::wcout << L"\nBIOS Sensors : skipped (" << err << L")\n";
    }
    return 0;
}

int CmdPerf(const std::vector<std::wstring>& args) {
    if (args.size() < 2) {
        std::wcerr << L"Usage: badomen perf set <eco|cool|quiet|balanced|performance|unleashed> [--no-win-sync]\n"
                   << L"       badomen perf raw <hex> [bios_fan:0|1]\n";
        return 2;
    }

    SystemInfo sys;
    std::wstring err;
    QuerySystemInfo(sys, err);

    HpWmiBios bios;
    if (!ConnectBiosOrExplain(bios)) return 1;
    OmenHardware hw(bios);

    std::wstring sub = ToLower(args[1]);
    if (sub == L"raw") {
        if (args.size() < 3 || args.size() > 4) {
            std::wcerr << L"Usage: badomen perf raw <hex> [bios_fan:0|1]\n";
            return 2;
        }
        uint32_t raw_byte = 0;
        if (!ParseUIntRange(args[2], 0, 255, raw_byte, 0)) {
            std::wcerr << L"Invalid byte value '" << args[2] << L"'.\n";
            return 2;
        }
        bool bios_fan = true;
        if (args.size() == 4 && !ParseOnOff(args[3], bios_fan)) {
            std::wcerr << L"Invalid bios_fan value '" << args[3] << L"'. Use: 0|1|on|off.\n";
            return 2;
        }
        if (!hw.SetThermalPolicyRaw(static_cast<uint8_t>(raw_byte), bios_fan, err)) {
            std::wcerr << L"Error setting raw thermal policy: " << err << L"\n";
            return 1;
        }
        std::wcout << L"Sent thermal policy 0x" << std::hex << std::uppercase << raw_byte
                   << std::dec << L" (fanControlByBios=" << (bios_fan ? 1 : 0) << L").\n";
        return 0;
    }

    if (sub == L"set") {
        if (args.size() < 3) {
            std::wcerr << L"Usage: badomen perf set <eco|cool|quiet|balanced|performance|unleashed> [--no-win-sync]\n";
            return 2;
        }
        ThermalProfile profile = ThermalProfile::Unknown;
        if (!ParseThermalProfile(args[2], profile)) {
            std::wcerr << L"Unknown profile '" << args[2] << L"'. Use: eco, cool, quiet, balanced, performance, unleashed.\n";
            return 2;
        }
        bool win_sync = true;
        for (size_t i = 3; i < args.size(); ++i) {
            if (ToLower(args[i]) == L"--no-win-sync") {
                win_sync = false;
            } else {
                std::wcerr << L"Unknown option: " << args[i] << L"\n";
                return 2;
            }
        }

        SystemDesignData design{};
        hw.GetSystemDesignData(design, sys.baseboard_product, err);
        ThermalPolicyVersion ver = design.valid ? design.thermal_policy_version : ThermalPolicyVersion::V0;

        if (!hw.SetThermalProfile(profile, ver, true, err)) {
            std::wcerr << L"Error setting thermal profile: " << err << L"\n";
            return 1;
        }
        std::wstring perr;
        GpuPowerState gp = GpuPowerForProfile(profile);
        bool gp_ok = hw.SetGpuPower(gp, perr);
        ProfilePowerTarget pt = ProfilePowerDefaults(
            profile, design.shipping_adapter_watts, design.two_byte_power_limit_supported,
            design.default_concurrent_tdp);
        bool pl_ok = hw.SetCpuPowerLimits(pt.pl1_watts, pt.pl2_watts, design.two_byte_power_limit_supported,
                                          perr, IsIntelCpuName(sys.cpu_name));
        if (pt.concurrent_tdp > 0) hw.SetConcurrentTdp(pt.concurrent_tdp, perr);

        AppConfig cfg{};
        LoadAppConfig(cfg);
        cfg.thermal_profile = profile;
        SaveAppConfig(cfg);
        uint8_t sent = EncodeThermalPolicyByte(profile, ver);
        std::wcout << L"Thermal profile set to " << ThermalProfileName(profile)
                   << L" (" << ThermalPolicyVersionName(ver) << L", code 0x"
                   << std::hex << std::uppercase << static_cast<int>(sent) << std::dec;
        if (pl_ok) std::wcout << L", PL1=" << pt.pl1_watts << L"W/PL2=" << pt.pl2_watts << L"W";
        if (gp_ok) std::wcout << L", cTGP=" << (gp.ctgp ? 1 : 0) << L"/PPAB=" << (gp.ppab ? 1 : 0);
        std::wcout << L").\n";

        if (win_sync) {
            WinPowerOverlay ov = WinPowerOverlay::Balanced;
            if (profile == ThermalProfile::Eco || profile == ThermalProfile::Cool || profile == ThermalProfile::Quiet) {
                ov = WinPowerOverlay::BestEfficiency;
            } else if (profile == ThermalProfile::Performance || profile == ThermalProfile::Unleashed) {
                ov = WinPowerOverlay::BestPerformance;
            }
            if (SetWinPowerOverlay(ov, err)) {
                std::wcout << L"Synced Windows Power Mode: " << WinPowerOverlayName(ov) << L"\n";
            }
        }
        return 0;
    }

    std::wcerr << L"Unknown perf subcommand '" << args[1] << L"'.\n";
    return 2;
}

int CmdFan(const std::vector<std::wstring>& args) {
    if (args.size() < 2) {
        std::wcerr << L"Usage: badomen fan <get|auto|max|set|rpm|dt|curve>\n";
        return 2;
    }

    std::wstring sub = ToLower(args[1]);
    if (sub == L"curve" || sub == L"curves") {
        if (args.size() < 3) {
            std::wcerr << L"Usage: badomen fan curve list\n"
                       << L"       badomen fan curve select <0-3|name>\n"
                       << L"       badomen fan curve rename <0-3> <new_name>\n"
                       << L"       badomen fan curve export <file.json> [--all]\n"
                       << L"       badomen fan curve import <file.json> [--slot <0-3>]\n";
            return 2;
        }
        AppConfig cfg{};
        LoadAppConfig(cfg);
        std::wstring csub = ToLower(args[2]);
        if (csub == L"list") {
            std::wcout << L"Saved Fan Curve Profiles (Active Slot: "
                       << static_cast<int>(cfg.fan_curve_bank.active_slot) << L"):\n";
            for (size_t i = 0; i < kFanCurveProfileCount; ++i) {
                const auto& p = cfg.fan_curve_bank.slots[i];
                std::wcout << (cfg.fan_curve_bank.active_slot == i ? L"  * [" : L"    [")
                           << i << L"] " << std::left << std::setw(14) << p.name << std::right
                           << L" : " << FormatFanCurve(p.points) << L"\n";
            }
            return 0;
        }
        if (csub == L"select") {
            if (args.size() < 4) {
                std::wcerr << L"Usage: badomen fan curve select <0-3|name>\n";
                return 2;
            }
            uint32_t slot = 0;
            bool found = ParseUIntRange(args[3], 0, static_cast<uint32_t>(kFanCurveProfileCount - 1), slot);
            if (!found) {
                std::wstring want = ToLower(args[3]);
                for (size_t i = 0; i < kFanCurveProfileCount; ++i) {
                    if (ToLower(cfg.fan_curve_bank.slots[i].name) == want) {
                        slot = static_cast<uint32_t>(i);
                        found = true;
                        break;
                    }
                }
            }
            if (!found) {
                std::wcerr << L"No fan curve profile matching '" << args[3] << L"'.\n";
                return 2;
            }
            cfg.fan_curve_bank.active_slot = static_cast<uint8_t>(slot);
            cfg.fan_curve_points = cfg.fan_curve_bank.Active().points;
            SaveAppConfig(cfg);
            std::wcout << L"Active fan curve profile set to [" << slot << L"] "
                       << cfg.fan_curve_bank.Active().name << L" ("
                       << FormatFanCurve(cfg.fan_curve_points) << L").\n";
            return 0;
        }
        if (csub == L"rename") {
            uint32_t slot = 0;
            if (args.size() < 5 || !ParseUIntRange(args[3], 0, static_cast<uint32_t>(kFanCurveProfileCount - 1), slot)) {
                std::wcerr << L"Usage: badomen fan curve rename <0-3> <new_name>\n";
                return 2;
            }
            cfg.fan_curve_bank.slots[slot].name =
                SanitizeProfileName(args[4], GetDefaultFanCurveSlot(slot).name);
            SaveAppConfig(cfg);
            std::wcout << L"Renamed fan curve slot [" << slot << L"] to '"
                       << cfg.fan_curve_bank.slots[slot].name << L"'.\n";
            return 0;
        }
        if (csub == L"export") {
            if (args.size() < 4 || args.size() > 5) {
                std::wcerr << L"Usage: badomen fan curve export <file.json> [--all]\n";
                return 2;
            }
            bool export_all = false;
            if (args.size() == 5) {
                if (ToLower(args[4]) == L"--all") {
                    export_all = true;
                } else {
                    std::wcerr << L"Unknown option '" << args[4] << L"'. Usage: badomen fan curve export <file.json> [--all]\n";
                    return 2;
                }
            }
            std::string json = export_all
                                   ? SerializeFanCurveBankJson(cfg.fan_curve_bank)
                                   : SerializeFanCurveProfileJson(cfg.fan_curve_bank.Active());
            std::wstring f_err;
            if (!ExportFanCurveFile(args[3], json, f_err)) {
                std::wcerr << L"Export failed: " << f_err << L"\n";
                return 1;
            }
            std::wcout << (export_all ? L"Exported all 4 fan curve profiles to "
                                      : (L"Exported profile '" + cfg.fan_curve_bank.Active().name + L"' to "))
                       << args[3] << L"\n";
            return 0;
        }
        if (csub == L"import") {
            if (args.size() < 4) {
                std::wcerr << L"Usage: badomen fan curve import <file.json> [--slot <0-3>]\n";
                return 2;
            }
            uint32_t target_slot = cfg.fan_curve_bank.active_slot;
            bool explicit_slot = false;
            if (args.size() > 4) {
                if (args.size() == 6 && ToLower(args[4]) == L"--slot") {
                    if (!ParseUIntRange(args[5], 0, static_cast<uint32_t>(kFanCurveProfileCount - 1), target_slot)) {
                        std::wcerr << L"Invalid slot index '" << args[5] << L"' (use 0-3).\n";
                        return 2;
                    }
                    explicit_slot = true;
                } else {
                    std::wcerr << L"Usage: badomen fan curve import <file.json> [--slot <0-3>]\n";
                    return 2;
                }
            }
            FanCurveImportResult res{};
            std::wstring f_err;
            if (!ImportFanCurveFile(args[3], res, f_err)) {
                std::wcerr << L"Import failed: " << f_err << L"\n";
                return 1;
            }
            if (res.is_bundle && !explicit_slot) {
                cfg.fan_curve_bank = res.bundle;
                cfg.fan_curve_points = cfg.fan_curve_bank.Active().points;
                SaveAppConfig(cfg);
                std::wcout << L"Imported 4-profile fan curve bundle (active: ["
                           << static_cast<int>(cfg.fan_curve_bank.active_slot) << L"] "
                           << cfg.fan_curve_bank.Active().name << L").\n";
            } else {
                cfg.fan_curve_bank.slots[target_slot] = res.single;
                cfg.fan_curve_bank.active_slot = static_cast<uint8_t>(target_slot);
                cfg.fan_curve_points = res.single.points;
                SaveAppConfig(cfg);
                std::wcout << L"Imported '" << res.single.name << L"' into slot ["
                           << target_slot << L"] (" << FormatFanCurve(res.single.points) << L").\n";
            }
            return 0;
        }
        std::wcerr << L"Unknown fan curve subcommand '" << args[2] << L"'.\n";
        return 2;
    }

    SystemInfo sys;
    std::wstring err;
    QuerySystemInfo(sys, err);

    HpWmiBios bios;
    if (!ConnectBiosOrExplain(bios)) return 1;
    OmenHardware hw(bios);

    if (sub == L"get") {
        std::vector<uint32_t> rpms;
        if (hw.GetFanSpeeds(rpms, err)) {
            for (size_t i = 0; i < rpms.size(); ++i) {
                std::wcout << L"Fan " << (i + 1) << L"       : " << rpms[i] << L" RPM\n";
            }
        } else {
            std::wcerr << L"Fan RPM read error: " << err << L"\n";
        }
        bool max_on = false;
        if (hw.GetMaxFan(max_on, err)) {
            std::wcout << L"Max Fan     : " << (max_on ? L"ON" : L"OFF") << L"\n";
        }
        FanTable table{};
        if (hw.GetFanTable(table, err)) {
            std::wcout << L"BIOS Fan Table (" << static_cast<int>(table.num_fans) << L" fans, "
                       << table.rows.size() << L" steps):\n";
            for (size_t i = 0; i < table.rows.size(); ++i) {
                std::wcout << L"  [" << std::setw(2) << i << L"] ";
                for (size_t f = 0; f < table.rows[i].fan_levels.size(); ++f) {
                    if (f > 0) std::wcout << L" / ";
                    std::wcout << (static_cast<int>(table.rows[i].fan_levels[f]) * 100) << L" RPM";
                }
                std::wcout << L"  (" << static_cast<int>(table.rows[i].acoustic_db) << L" dB)\n";
            }
        }
        return 0;
    }

    if (sub == L"max") {
        bool on = false;
        if (args.size() < 3 || !ParseOnOff(args[2], on)) {
            std::wcerr << L"Usage: badomen fan max <on|off>\n";
            return 2;
        }
        if (!hw.SetMaxFan(on, err)) {
            std::wcerr << L"Error setting Max Fan: " << err << L"\n";
            return 1;
        }
        std::wcout << L"Max Fan set to " << (on ? L"ON" : L"OFF") << L".\n";
        return 0;
    }

    if (sub == L"auto") {
        AppConfig cfg{};
        LoadAppConfig(cfg);
        ThermalProfile profile = cfg.thermal_profile;
        if (args.size() >= 3) {
            if (!ParseThermalProfile(args[2], profile)) {
                std::wcerr << L"Unknown profile '" << args[2] << L"'.\n";
                return 2;
            }
        }
        SystemDesignData design{};
        hw.GetSystemDesignData(design, sys.baseboard_product, err);
        ThermalPolicyVersion ver = design.valid ? design.thermal_policy_version : ThermalPolicyVersion::V0;
        if (!hw.SetFanAuto(profile, ver, err)) {
            std::wcerr << L"Error resetting fans to Auto: " << err << L"\n";
            return 1;
        }
        std::wcout << L"Fans returned to BIOS Auto (" << ThermalProfileName(profile) << L").\n";
        return 0;
    }

    if (sub == L"set") {
        uint32_t pct = 0;
        if (args.size() < 3 || args.size() > 4 || !ParseUIntRange(args[2], 0, 100, pct)) {
            std::wcerr << L"Usage: badomen fan set <0-100> [--keepalive]\n";
            return 2;
        }
        bool keepalive = false;
        if (args.size() == 4) {
            if (ToLower(args[3]) == L"--keepalive") {
                keepalive = true;
            } else {
                std::wcerr << L"Unknown option '" << args[3] << L"'. Usage: badomen fan set <0-100> [--keepalive]\n";
                return 2;
            }
        }

        FanTable table{};
        if (!hw.GetFanTable(table, err)) {
            std::wcerr << L"Error reading BIOS fan table: " << err << L"\n";
            return 1;
        }
        AppConfig cfg{};
        LoadAppConfig(cfg);
        SystemDesignData design{};
        hw.GetSystemDesignData(design, sys.baseboard_product, err);
        ThermalPolicyVersion ver = design.valid ? design.thermal_policy_version : ThermalPolicyVersion::V0;
        hw.EnterSoftwareFanControl(cfg.thermal_profile, ver, err);

        std::vector<uint8_t> lvls = FanLevelsForPercent(table, static_cast<uint8_t>(pct));
        if (!hw.SetFanLevels(lvls, err)) {
            std::wcerr << L"Error setting fan speed: " << err << L"\n";
            return 1;
        }
        std::wcout << L"Fan speed set to " << pct << L"% (target:";
        for (uint8_t l : lvls) std::wcout << L" " << (static_cast<int>(l) * 100) << L"RPM";
        std::wcout << L").\n";

        if (keepalive) {
            g_stop_requested.store(false);
            SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);
            std::wcout << L"Keepalive active (refreshing every 25s; Ctrl+C to stop and restore BIOS Auto)...\n";
            int ticks = 0;
            while (!g_stop_requested.load()) {
                Sleep(250);
                if (++ticks >= 100 && !g_stop_requested.load()) {
                    ticks = 0;
                    std::wstring kerr;
                    if (!hw.SetFanLevels(lvls, kerr)) {
                        std::wcerr << L"Warning: keepalive fan write failed: " << kerr << L"\n";
                    }
                }
            }
            std::wstring aerr;
            hw.SetFanAuto(cfg.thermal_profile, ver, aerr);
            std::wcout << L"\nStopped. Fans restored to BIOS Auto (" << ThermalProfileName(cfg.thermal_profile) << L").\n";
        } else {
            std::wcout << L"Note: HP BIOS resets manual fan levels to Auto after ~120s without refresh. Use --keepalive or GUI to hold.\n";
        }
        return 0;
    }

    if (sub == L"rpm") {
        if (args.size() < 3 || args.size() > 5) {
            std::wcerr << L"Usage: badomen fan rpm <fan1_rpm> [fan2_rpm] [fan3_rpm]\n";
            return 2;
        }
        std::vector<uint8_t> lvls;
        for (size_t i = 2; i < args.size(); ++i) {
            uint32_t rpm = 0;
            if (!ParseUIntRange(args[i], 0, 10000, rpm)) {
                std::wcerr << L"Invalid RPM value '" << args[i] << L"'.\n";
                return 2;
            }
            lvls.push_back(static_cast<uint8_t>(std::min<uint32_t>((rpm + 50u) / 100u, 100u)));
        }
        if (lvls.size() == 1) lvls.push_back(lvls[0]);
        AppConfig cfg{};
        LoadAppConfig(cfg);
        SystemDesignData design{};
        hw.GetSystemDesignData(design, sys.baseboard_product, err);
        ThermalPolicyVersion ver = design.valid ? design.thermal_policy_version : ThermalPolicyVersion::V0;
        hw.EnterSoftwareFanControl(cfg.thermal_profile, ver, err);
        if (!hw.SetFanLevels(lvls, err)) {
            std::wcerr << L"Error setting fan RPMs: " << err << L"\n";
            return 1;
        }
        std::wcout << L"Manual fan levels sent (100-RPM units):";
        for (uint8_t l : lvls) std::wcout << L" " << (static_cast<int>(l) * 100) << L"RPM";
        std::wcout << L"\n";
        return 0;
    }

    if (sub == L"dt" || sub == L"desktop") {
        if (args.size() < 3) {
            std::wcerr << L"Usage: badomen fan dt get | set <p0|skip> [p1..p6]\n";
            return 2;
        }
        std::wstring dsub = ToLower(args[2]);
        if (dsub == L"get") {
            std::vector<FanRole> roles;
            bool cc = false;
            hw.GetFanRoles(roles, cc, err);
            std::vector<uint8_t> lvls;
            if (!hw.GetDesktopFanLevels(lvls, err)) {
                std::wcerr << L"Error reading desktop fan levels: " << err << L"\n";
                return 1;
            }
            std::wcout << L"Desktop Fan Slots (" << lvls.size() << L"):\n";
            for (size_t i = 0; i < lvls.size(); ++i) {
                const wchar_t* rname = (i < roles.size()) ? FanRoleName(roles[i]) : L"Unknown";
                std::wcout << L"  Slot " << i << L" (" << rname << L") : " << static_cast<int>(lvls[i]) << L"\n";
            }
            return 0;
        }
        if (dsub == L"set") {
            if (args.size() < 4) {
                std::wcerr << L"Usage: badomen fan dt set <0-100|skip> [slot1..slot6]\n";
                return 2;
            }
            std::vector<uint8_t> lvls(7, 0xFFu);
            for (size_t i = 3; i < args.size() && (i - 3) < 7; ++i) {
                std::wstring tok = ToLower(args[i]);
                if (tok == L"skip" || tok == L"-" || tok == L"x") {
                    lvls[i - 3] = 0xFFu;
                } else {
                    uint32_t pct = 0;
                    if (!ParseUIntRange(tok, 0, 100, pct)) {
                        std::wcerr << L"Invalid slot duty '" << args[i] << L"' (use 0-100 or skip).\n";
                        return 2;
                    }
                    lvls[i - 3] = static_cast<uint8_t>(pct);
                }
            }
            if (!hw.SetDesktopFanLevels(lvls, err)) {
                std::wcerr << L"Error setting desktop fan duties: " << err << L"\n";
                return 1;
            }
            std::wcout << L"Desktop fan duties sent (0x20008/0x32):";
            for (size_t i = 0; i < 7; ++i) {
                if (lvls[i] == 0xFFu) std::wcout << L" [skip]";
                else std::wcout << L" " << static_cast<int>(lvls[i]) << L"%";
            }
            std::wcout << L"\n";
            return 0;
        }
        std::wcerr << L"Usage: badomen fan dt get | set <0-100|skip> [slot1..slot6]\n";
        return 2;
    }

    std::wcerr << L"Unknown fan subcommand '" << args[1] << L"'.\n";
    return 2;
}

int CmdGpu(const std::vector<std::wstring>& args) {
    if (args.size() < 2) {
        std::wcerr << L"Usage: badomen gpu <get|set|fps|oc>\n";
        return 2;
    }

    std::wstring sub = ToLower(args[1]);
    if (sub == L"fps") {
        if (args.size() < 3) {
            std::wcerr << L"Usage: badomen gpu fps get | set <0|20-1000>\n";
            return 2;
        }
        NvApiController nv;
        std::wstring err;
        std::wstring fsub = ToLower(args[2]);
        if (fsub == L"get") {
            uint32_t fps = 0;
            if (!nv.GetMaxFrameRate(fps, err)) {
                std::wcerr << L"Error reading NVIDIA Max Frame Rate: " << err << L"\n";
                return 1;
            }
            std::wcout << L"NVIDIA Global Max Frame Rate : "
                       << (fps == 0 ? L"Off (0)" : (std::to_wstring(fps) + L" FPS")) << L"\n";
            return 0;
        }
        if (fsub == L"set") {
            uint32_t fps = 0;
            if (args.size() < 4 || !ParseUIntRange(args[3], 0, 1000, fps) || !IsValidMaxFrameRate(fps)) {
                std::wcerr << L"Usage: badomen gpu fps set <0|20-1000>\n";
                return 2;
            }
            if (!nv.SetMaxFrameRate(fps, err)) {
                std::wcerr << L"Error setting NVIDIA Max Frame Rate: " << err << L"\n";
                return 1;
            }
            std::wcout << L"NVIDIA Global Max Frame Rate set to: "
                       << (fps == 0 ? L"Off (0)" : (std::to_wstring(fps) + L" FPS")) << L"\n";
            return 0;
        }
        std::wcerr << L"Usage: badomen gpu fps get | set <0|20-1000>\n";
        return 2;
    }

    if (sub == L"oc") {
        if (args.size() < 3) {
            std::wcerr << L"Usage: badomen gpu oc get | set <core_mhz> <mem_mhz> | reset\n";
            return 2;
        }
        NvApiController nv;
        std::wstring err;
        std::wstring osub = ToLower(args[2]);
        if (osub == L"get") {
            NvGpuClockInfo ci{};
            if (!nv.GetClockOffsets(ci, err)) {
                std::wcerr << L"Error reading NVIDIA GPU clock offsets: " << err << L"\n";
                return 1;
            }
            std::wcout << L"NVIDIA GPU P0 Clock Offsets (Editable: " << (ci.editable ? L"Yes" : L"No") << L"):\n";
            std::wcout << L"  Core Offset   : " << (ci.core_offset_mhz >= 0 ? L"+" : L"")
                       << ci.core_offset_mhz << L" MHz (range " << ci.core_min_mhz << L".." << ci.core_max_mhz << L")\n";
            std::wcout << L"  Memory Offset : " << (ci.mem_offset_mhz >= 0 ? L"+" : L"")
                       << ci.mem_offset_mhz << L" MHz (range " << ci.mem_min_mhz << L".." << ci.mem_max_mhz << L")\n";
            return 0;
        }
        if (osub == L"reset") {
            if (!nv.SetClockOffsets(0, 0, err)) {
                std::wcerr << L"Error resetting GPU clock offsets: " << err << L"\n";
                return 1;
            }
            std::wcout << L"NVIDIA GPU P0 clock offsets reset to +0 / +0 MHz.\n";
            return 0;
        }
        if (osub == L"set") {
            if (args.size() != 5) {
                std::wcerr << L"Usage: badomen gpu oc set <core_mhz> <mem_mhz>\n";
                return 2;
            }
            int core = 0, mem = 0;
            if (!ParseIntRange(args[3], -2000, 2000, core) || !ParseIntRange(args[4], -2000, 2000, mem)) {
                std::wcerr << L"Core and Memory offsets must be signed integers (-2000..2000 MHz).\n";
                return 2;
            }
            if (!nv.SetClockOffsets(core, mem, err)) {
                std::wcerr << L"Error setting GPU clock offsets: " << err << L"\n";
                return 1;
            }
            NvGpuClockInfo after{};
            if (nv.GetClockOffsets(after, err)) {
                std::wcout << L"NVIDIA GPU P0 clock offsets applied: Core "
                           << (after.core_offset_mhz >= 0 ? L"+" : L"") << after.core_offset_mhz
                           << L" MHz, Memory " << (after.mem_offset_mhz >= 0 ? L"+" : L"")
                           << after.mem_offset_mhz << L" MHz.\n";
            } else {
                std::wcout << L"NVIDIA GPU P0 clock offsets applied.\n";
            }
            return 0;
        }
        std::wcerr << L"Usage: badomen gpu oc get | set <core_mhz> <mem_mhz> | reset\n";
        return 2;
    }

    HpWmiBios bios;
    if (!ConnectBiosOrExplain(bios)) return 1;
    OmenHardware hw(bios);

    if (sub == L"get") {
        uint8_t mask = 0;
        bool legacy = false;
        std::wstring err;
        if (hw.GetSupportedGpuModes(mask, legacy, err)) {
            std::wcout << L"Supported modes : " << FormatGpuSupportMask(mask) << L"\n";
        }
        GpuMode mode = GpuMode::Unknown;
        bool no_reboot = false;
        if (!hw.GetGpuMode(mode, no_reboot, err)) {
            std::wcerr << L"Error reading GPU mode: " << err << L"\n";
            return 1;
        }
        std::wcout << L"Current mode    : " << GpuModeDescription(mode) << L"\n";
        return 0;
    }

    if (sub == L"set") {
        if (args.size() < 3) {
            std::wcerr << L"Usage: badomen gpu set <hybrid|discrete|uma|optimus> [--force] [--no-reboot-flag]\n";
            return 2;
        }
        GpuMode target = GpuMode::Unknown;
        if (!ParseGpuMode(args[2], target)) {
            std::wcerr << L"Unknown GPU mode '" << args[2] << L"'.\n";
            return 2;
        }
        bool force = false;
        bool no_reboot_flag = false;
        for (size_t i = 3; i < args.size(); ++i) {
            std::wstring f = ToLower(args[i]);
            if (f == L"--force") force = true;
            else if (f == L"--no-reboot-flag") no_reboot_flag = true;
            else {
                std::wcerr << L"Unknown option: " << args[i] << L"\n";
                return 2;
            }
        }

        std::wstring err;
        if (!hw.SetGpuMode(target, force, no_reboot_flag, err)) {
            std::wcerr << L"Error setting GPU mode: " << err << L"\n";
            return 1;
        }
        std::wcout << L"BIOS GPU mode set to: " << GpuModeDescription(target) << L"\n";
        if (!no_reboot_flag) {
            std::wcout << L"Reboot your laptop for the BIOS MUX switch to take effect.\n";
        }
        return 0;
    }

    std::wcerr << L"Unknown gpu subcommand '" << args[1] << L"'.\n";
    return 2;
}

int CmdGpuPower(const std::vector<std::wstring>& args) {
    if (args.size() < 2) {
        std::wcerr << L"Usage: badomen gpupower get | set <min|med|max> | set <ctgp:0|1> <ppab:0|1> <dstate:1-5>\n";
        return 2;
    }
    HpWmiBios bios;
    if (!ConnectBiosOrExplain(bios)) return 1;
    OmenHardware hw(bios);
    std::wstring err;
    std::wstring sub = ToLower(args[1]);

    if (sub == L"get") {
        GpuPowerState st{};
        if (!hw.GetGpuPower(st, err)) {
            std::wcerr << L"Error reading GPU power state: " << err << L"\n";
            return 1;
        }
        std::wcout << L"cTGP (Custom TGP)     : " << (st.ctgp ? L"ON" : L"OFF") << L"\n";
        std::wcout << L"PPAB (Dynamic Boost)  : " << (st.ppab ? L"ON" : L"OFF") << L"\n";
        std::wcout << L"D-State               : D" << static_cast<int>(st.dstate) << L"\n";
        std::wcout << L"GPS                   : " << static_cast<int>(st.gps) << L"\n";
        return 0;
    }

    if (sub == L"set") {
        GpuPowerState st{};
        if (args.size() == 3) {
            std::wstring p = ToLower(args[2]);
            if (p == L"min" || p == L"low") {
                st = {false, false, 1, 87};
            } else if (p == L"med" || p == L"medium" || p == L"balanced") {
                st = {true, false, 1, 87};
            } else if (p == L"max" || p == L"high" || p == L"boost") {
                st = {true, true, 1, 87};
            } else {
                std::wcerr << L"Unknown preset '" << args[2] << L"'. Use: min, med, max.\n";
                return 2;
            }
        } else if (args.size() >= 5) {
            uint32_t c = 0, p = 0, d = 1;
            if (!ParseUIntRange(args[2], 0, 1, c) ||
                !ParseUIntRange(args[3], 0, 1, p) ||
                !ParseUIntRange(args[4], 1, 5, d)) {
                std::wcerr << L"Expected: <ctgp:0|1> <ppab:0|1> <dstate:1-5>\n";
                return 2;
            }
            st = {c != 0, p != 0, static_cast<uint8_t>(d), 87};
        } else {
            std::wcerr << L"Usage: badomen gpupower set <min|med|max> OR set <ctgp> <ppab> <dstate>\n";
            return 2;
        }

        if (!hw.SetGpuPower(st, err)) {
            std::wcerr << L"Error setting GPU power: " << err << L"\n";
            return 1;
        }
        // Re-apply Concurrent TDP (TPP) after 0x20008/0x22 when both cTGP & PPAB are enabled.
        if (st.ctgp && st.ppab) {
            SystemInfo sys{};
            std::wstring serr;
            QuerySystemInfo(sys, serr);
            SystemDesignData design{};
            if (hw.GetSystemDesignData(design, sys.baseboard_product, serr)) {
                ProfilePowerTarget pt = ProfilePowerDefaults(
                    ThermalProfile::Performance, design.shipping_adapter_watts,
                    design.two_byte_power_limit_supported, design.default_concurrent_tdp);
                if (pt.concurrent_tdp > 0) hw.SetConcurrentTdp(pt.concurrent_tdp, serr);
            }
        }
        std::wcout << L"GPU power updated: cTGP=" << (st.ctgp ? L"ON" : L"OFF")
                   << L", PPAB=" << (st.ppab ? L"ON" : L"OFF")
                   << L", D-State=D" << static_cast<int>(st.dstate) << L"\n";
        return 0;
    }

    std::wcerr << L"Unknown gpupower subcommand '" << args[1] << L"'.\n";
    return 2;
}

int CmdHid(const std::vector<std::wstring>& args) {
    if (args.size() < 2) {
        std::wcerr << L"Usage: badomen hid list | set <#RRGGBB> [intensity:0-255]\n";
        return 2;
    }
    std::wstring sub = ToLower(args[1]);
    auto devs = EnumerateHidLightingDevices();
    if (sub == L"list") {
        PrintHidDevices(devs);
        return 0;
    }
    if (sub == L"set") {
        if (args.size() < 3) {
            std::wcerr << L"Usage: badomen hid set <#RRGGBB> [intensity:0-255]\n";
            return 2;
        }
        RgbColor c{};
        if (!ParseHexColor(args[2], c)) {
            std::wcerr << L"Invalid hex color '" << args[2] << L"'.\n";
            return 2;
        }
        uint32_t intensity = 255;
        if (args.size() >= 4 && !ParseUIntRange(args[3], 0, 255, intensity)) {
            std::wcerr << L"Intensity must be 0-255.\n";
            return 2;
        }
        // Prefer physical HID LampArray devices over virtual VHF devices.
        const HidLightingDevice* target = nullptr;
        for (const auto& d : devs) {
            if (d.is_lamp_array && !d.is_virtual_vhf && d.lamp_count > 0) { target = &d; break; }
        }
        if (!target) {
            for (const auto& d : devs) {
                if (d.is_lamp_array && d.lamp_count > 0) { target = &d; break; }
            }
        }
        if (!target) {
            std::wcerr << L"No USB HID LampArray lighting device found.\n";
            return 1;
        }
        std::wstring err;
        if (!SetLampArraySolidColor(*target, c.r, c.g, c.b, static_cast<uint8_t>(intensity), err)) {
            std::wcerr << L"HID LampArray write failed: " << err << L"\n";
            return 1;
        }
        std::wcout << L"HID LampArray (" << target->lamp_count << L" lamps) set to "
                   << FormatHexColor(c) << L".\n";
        return 0;
    }
    std::wcerr << L"Unknown hid subcommand '" << args[1] << L"'.\n";
    return 2;
}

int CmdDisplay(const std::vector<std::wstring>& args) {
    if (args.size() < 2) {
        std::wcerr << L"Usage: badomen display get | set <hz>\n";
        return 2;
    }
    std::wstring sub = ToLower(args[1]);
    DisplayModeInfo info{};
    if (!QueryPrimaryDisplayMode(info)) {
        std::wcerr << L"Failed to query primary display.\n";
        return 1;
    }
    if (sub == L"get") {
        std::wcout << L"Resolution : " << info.width << L"x" << info.height << L"\n";
        std::wcout << L"Current Hz : " << info.current_hz << L" Hz\n";
        std::wcout << L"Supported  :";
        for (uint32_t hz : info.supported_hz) std::wcout << L" " << hz << L"Hz";
        std::wcout << L"\n";
        return 0;
    }
    if (sub == L"set") {
        uint32_t hz = 0;
        if (args.size() < 3 || !ParseUIntRange(args[2], 24, 1000, hz)) {
            std::wcerr << L"Usage: badomen display set <hz>\n";
            return 2;
        }
        std::wstring err;
        if (!SetPrimaryDisplayRefreshRate(hz, err)) {
            std::wcerr << L"Error: " << err << L"\n";
            return 1;
        }
        std::wcout << L"Primary display refresh rate set to " << hz << L" Hz.\n";
        return 0;
    }
    std::wcerr << L"Unknown display subcommand '" << args[1] << L"'.\n";
    return 2;
}

int CmdPower(const std::vector<std::wstring>& args) {
    if (args.size() < 2) {
        std::wcerr << L"Usage: badomen power get | set <efficiency|balanced|performance>\n";
        return 2;
    }
    std::wstring sub = ToLower(args[1]);
    if (sub == L"get") {
        WinPowerOverlay ov = WinPowerOverlay::Unknown;
        if (!GetWinPowerOverlay(ov)) {
            std::wcerr << L"Failed to read Windows Power Mode overlay.\n";
            return 1;
        }
        std::wcout << L"Windows Power Mode: " << WinPowerOverlayName(ov) << L"\n";
        return 0;
    }
    if (sub == L"set") {
        WinPowerOverlay ov = WinPowerOverlay::Unknown;
        if (args.size() < 3 || !ParseWinPowerOverlay(args[2], ov)) {
            std::wcerr << L"Usage: badomen power set <efficiency|balanced|performance>\n";
            return 2;
        }
        std::wstring err;
        if (!SetWinPowerOverlay(ov, err)) {
            std::wcerr << L"Error: " << err << L"\n";
            return 1;
        }
        std::wcout << L"Windows Power Mode set to: " << WinPowerOverlayName(ov) << L"\n";
        return 0;
    }
    std::wcerr << L"Unknown power subcommand '" << args[1] << L"'.\n";
    return 2;
}

int CmdWatch(const std::vector<std::wstring>& args) {
    bool launch_gui = false;
    for (size_t i = 1; i < args.size(); ++i) {
        if (ToLower(args[i]) == L"--launch-gui") {
            launch_gui = true;
        } else {
            std::wcerr << L"Unknown option: " << args[i] << L"\n";
            return 2;
        }
    }

    HpWmiBios bios;
    if (!ConnectBiosOrExplain(bios)) return 1;

    std::wstring err;
    if (FAILED(bios.StartEventWatch(err))) {
        std::wcerr << L"Error: " << err << L"\n";
        return 1;
    }

    g_stop_requested.store(false);
    SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);

    std::wcout << L"Watching HP BIOS hardware events (OMEN Key, Fn+P, Fn+F4)... Press Ctrl+C to stop.\n";
    constexpr HRESULT kWbemTimedOut = static_cast<HRESULT>(0x00040004L);
    while (!g_stop_requested.load()) {
        BiosEvent ev{};
        HRESULT hr = S_OK;
        if (bios.PollEvent(ev, 500, &hr)) {
            std::wcout << L"[EVENT] " << DescribeBiosEvent(ev)
                       << L" (ID=" << ev.event_id << L", Data=0x"
                       << std::hex << std::uppercase << ev.event_data << std::dec << L")\n";
            if (launch_gui &&
                ev.event_id == bios_event::kEventHotkey &&
                ev.event_data == bios_event::kDataOmenKey) {
                wchar_t self_path[MAX_PATH]{};
                DWORD len = GetModuleFileNameW(nullptr, self_path, MAX_PATH);
                if (len > 0 && len < MAX_PATH) {
                    std::wstring dir(self_path, len);
                    size_t slash = dir.find_last_of(L"\\/");
                    std::wstring gui_exe = (slash != std::wstring::npos ? dir.substr(0, slash + 1) : L"") +
                                           L"badomen-gui.exe";
                    STARTUPINFOW si{};
                    si.cb = sizeof(si);
                    PROCESS_INFORMATION pi{};
                    if (CreateProcessW(gui_exe.c_str(), nullptr, nullptr, nullptr, FALSE,
                                       0, nullptr, nullptr, &si, &pi)) {
                        CloseHandle(pi.hProcess);
                        CloseHandle(pi.hThread);
                    }
                }
            }
        } else if (hr != kWbemTimedOut && hr != S_OK) {
            std::wcerr << L"WMI event stream interrupted (" << FormatHResult(hr) << L").\n";
            bios.StopEventWatch();
            return 1;
        }
    }
    bios.StopEventWatch();
    std::wcout << L"\nStopped watching BIOS events.\n";
    return 0;
}

int CmdRgb(const std::vector<std::wstring>& args) {
    if (args.size() < 2) {
        std::wcerr << L"Usage: badomen rgb <get|set|zone|on|off|brightness|idle|preset|anim>\n";
        return 2;
    }

    std::wstring sub = ToLower(args[1]);
    if (sub == L"anim" || sub == L"animate" || sub == L"effect") {
        if (args.size() < 3) {
            std::wcerr << L"Usage: badomen rgb anim <wave|breathe|cycle|scanner|fire|cyber|starlight|thermal> "
                       << L"[--speed 1-100] [--reverse] [--fps 5-30] [--color #RRGGBB]\n";
            return 2;
        }
        RgbAnimConfig cfg{};
        if (!ParseRgbEffect(args[2], cfg.effect) || cfg.effect == RgbEffect::Static) {
            std::wcerr << L"Unknown effect '" << args[2]
                       << L"'. Effects: wave, breathe, cycle, scanner, fire, cyber, starlight, thermal.\n";
            return 2;
        }
        uint32_t fps = 15;
        bool has_custom_color = false;
        RgbColor custom_col{230, 16, 32};

        for (size_t i = 3; i < args.size(); ++i) {
            std::wstring opt = ToLower(args[i]);
            if (opt == L"--reverse" || opt == L"-r") {
                cfg.reverse = true;
            } else if (opt == L"--speed" || opt == L"-s") {
                if (i + 1 >= args.size()) {
                    std::wcerr << L"Missing value for " << args[i] << L" (expected 1-100).\n";
                    return 2;
                }
                uint32_t spd = 50;
                if (!ParseUIntRange(args[++i], 1, 100, spd)) {
                    std::wcerr << L"Speed must be 1-100.\n";
                    return 2;
                }
                cfg.speed = static_cast<uint8_t>(spd);
            } else if (opt == L"--fps") {
                if (i + 1 >= args.size()) {
                    std::wcerr << L"Missing value for --fps (expected 5-30).\n";
                    return 2;
                }
                if (!ParseUIntRange(args[++i], 5, 30, fps)) {
                    std::wcerr << L"FPS must be 5-30.\n";
                    return 2;
                }
            } else if (opt == L"--color" || opt == L"-c") {
                if (i + 1 >= args.size()) {
                    std::wcerr << L"Missing value for " << args[i] << L" (expected #RRGGBB).\n";
                    return 2;
                }
                if (!ParseHexColor(args[++i], custom_col)) {
                    std::wcerr << L"Invalid hex color for --color.\n";
                    return 2;
                }
                has_custom_color = true;
            } else {
                std::wcerr << L"Unknown option: " << args[i] << L"\n";
                return 2;
            }
        }

        // Try HP WMI BIOS first; fall back to physical USB HID LampArray if non-elevated.
        HpWmiBios bios;
        std::wstring err;
        bool use_wmi = SUCCEEDED(bios.Connect(err));
        HidLightingDevice hid_dev{};
        HidLampSession hid_session;
        bool use_hid = false;

        if (!use_wmi) {
            auto devs = EnumerateHidLightingDevices();
            for (const auto& d : devs) {
                if (d.is_lamp_array && !d.is_virtual_vhf && d.lamp_count > 0) {
                    hid_dev = d;
                    use_hid = true;
                    break;
                }
            }
            if (!use_hid) {
                for (const auto& d : devs) {
                    if (d.is_lamp_array && d.lamp_count > 0) {
                        hid_dev = d;
                        use_hid = true;
                        break;
                    }
                }
            }
        }

        if (!use_wmi && !use_hid) {
            std::wcerr << L"Error: " << err << L"\n";
            if (!IsProcessElevated()) {
                std::wcerr << L"Hint: Run from an Administrator terminal for WMI RGB animations.\n";
            }
            return 1;
        }

        OmenHardware hw(bios);
        std::vector<uint8_t> cached_buf;
        FourZoneColors original_colors{};
        bool have_original = false;

        if (use_wmi) {
            if (!hw.ReadRawFourZoneBuffer(cached_buf, err)) {
                std::wcerr << L"Error reading BIOS RGB buffer: " << err << L"\n";
                return 1;
            }
            have_original = DecodeFourZoneBuffer(cached_buf, original_colors);
            cfg.base_colors = have_original ? original_colors : FourZoneColors{};
            BacklightState bl{};
            if (hw.GetBacklight(bl, err) && !bl.enabled) {
                hw.SetBacklight(true, bl.brightness == 0 ? 100 : bl.brightness, err);
            }
        } else if (use_hid) {
            if (!hid_session.Open(hid_dev, err)) {
                std::wcerr << L"Error opening HID LampArray: " << err << L"\n";
                return 1;
            }
        }
        if (has_custom_color) {
            cfg.base_colors.zones.fill(custom_col);
        }

        NvmlMonitor nvml;
        AcpiThermalMonitor acpi_temp;
        g_stop_requested.store(false);
        SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);

        std::wcout << L"Running '" << RgbEffectName(cfg.effect) << L"' animation ("
                   << (use_wmi ? L"WMI BIOS" : L"USB HID LampArray")
                   << L", speed=" << static_cast<int>(cfg.speed)
                   << L", " << fps << L" FPS"
                   << (cfg.reverse ? L", reversed" : L"")
                   << L")... Press Ctrl+C to stop.\n";

        LARGE_INTEGER freq{}, start_tick{}, now_tick{};
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&start_tick);
        const double inv_freq = (freq.QuadPart > 0) ? (1.0 / static_cast<double>(freq.QuadPart)) : 0.0;
        const DWORD frame_ms = std::max<DWORD>(16, 1000u / fps);
        double last_temp_poll = -10.0;
        FourZoneColors last_sent{};
        bool have_last = false;

        while (!g_stop_requested.load()) {
            QueryPerformanceCounter(&now_tick);
            double elapsed = static_cast<double>(now_tick.QuadPart - start_tick.QuadPart) * inv_freq;

            if (cfg.effect == RgbEffect::ThermalVitals && (elapsed - last_temp_poll) >= 1.0) {
                last_temp_poll = elapsed;
                int hottest = -1;
                int ct = acpi_temp.SampleMaxTempC();
                if (ct > hottest) hottest = ct;
                NvidiaTelemetry nt{};
                if (nvml.Available() && nvml.Poll(nt) && nt.temp_c > hottest) {
                    hottest = nt.temp_c;
                }
                if (use_wmi) {
                    BiosSensors s = hw.GetBiosSensors();
                    int chassis_t = (s.ir_temp_c >= 0) ? s.ir_temp_c : s.ambient_temp_c;
                    if (chassis_t > hottest) hottest = chassis_t;
                    if (s.pch_temp_c > hottest) hottest = s.pch_temp_c;
                }
                if (hottest > 0) cfg.thermal_temp_c = hottest;
            }

            FourZoneColors frame = EvaluateRgbAnimation(cfg, elapsed);
            if (!have_last || !FourZoneColorsEqual(frame, last_sent)) {
                if (use_wmi) {
                    hw.WriteFourZoneColorsCached(cached_buf, frame, err);
                } else if (use_hid) {
                    hid_session.SetSolidColor(frame.zones[0].r, frame.zones[0].g, frame.zones[0].b, 255, err);
                }
                last_sent = frame;
                have_last = true;
            }
            Sleep(frame_ms);
        }

        if (use_wmi && have_original) {
            hw.WriteFourZoneColorsCached(cached_buf, original_colors, err);
            std::wcout << L"\nStopped. Restored previous keyboard colors.\n";
        } else if (use_hid) {
            hid_session.Close(true);
            std::wcout << L"\nStopped. Released HID LampArray control.\n";
        } else {
            std::wcout << L"\nStopped.\n";
        }
        return 0;
    }

    // Allow `badomen rgb set <#RRGGBB>` to fall back to USB HID LampArray when WMI is unavailable.
    HpWmiBios bios;
    std::wstring err;
    HRESULT wmi_hr = bios.Connect(err);
    if (FAILED(wmi_hr)) {
        if (sub == L"set" && args.size() == 3) {
            RgbColor c{};
            if (!ParseHexColor(args[2], c)) {
                std::wcerr << L"Invalid hex color '" << args[2] << L"'. Use #RRGGBB.\n";
                return 2;
            }
            auto devs = EnumerateHidLightingDevices();
            const HidLightingDevice* target = nullptr;
            for (const auto& d : devs) {
                if (d.is_lamp_array && !d.is_virtual_vhf && d.lamp_count > 0) { target = &d; break; }
            }
            if (!target) {
                for (const auto& d : devs) {
                    if (d.is_lamp_array && d.lamp_count > 0) { target = &d; break; }
                }
            }
            if (target) {
                std::wstring herr;
                if (SetLampArraySolidColor(*target, c.r, c.g, c.b, 255, herr)) {
                    std::wcout << L"Applied RGB color via USB HID LampArray (" << target->lamp_count
                               << L" lamps): " << FormatHexColor(c) << L"\n";
                    return 0;
                }
            }
        }
        std::wcerr << L"Error: " << err << L"\n";
        if (wmi_hr == static_cast<HRESULT>(0x80041003L) || wmi_hr == E_ACCESSDENIED || !IsProcessElevated()) {
            std::wcerr << L"Hint: HP's root\\wmi BIOS interface requires an elevated (Administrator) terminal.\n";
        }
        return 1;
    }
    OmenHardware hw(bios);

    KeyboardLightingType kb_type = KeyboardLightingType::Unknown;
    hw.GetKeyboardLightingType(kb_type, err);
    uint8_t zones = ZoneCountForLightingType(kb_type);
    if (zones == 0) zones = 4;

    if (sub == L"get") {
        FourZoneColors colors{};
        BacklightState bl{};
        if (!hw.GetFourZoneColors(colors, err)) {
            std::wcerr << L"Error reading RGB colors: " << err << L"\n";
            return 1;
        }
        if (!hw.GetBacklight(bl, err)) {
            std::wcerr << L"Error reading backlight state: " << err << L"\n";
            return 1;
        }
        PrintRgbState(colors, bl, zones);
        return 0;
    }

    if (sub == L"set") {
        FourZoneColors colors{};
        if (args.size() == 3) {
            RgbColor c{};
            if (!ParseHexColor(args[2], c)) {
                std::wcerr << L"Invalid hex color '" << args[2] << L"'. Use #RRGGBB.\n";
                return 2;
            }
            colors.zones.fill(c);
        } else if (args.size() == 6) {
            for (size_t i = 0; i < 4; ++i) {
                if (!ParseHexColor(args[2 + i], colors.zones[i])) {
                    std::wcerr << L"Invalid hex color '" << args[2 + i] << L"' for zone " << i << L".\n";
                    return 2;
                }
            }
        } else {
            std::wcerr << L"Usage: badomen rgb set <#RRGGBB>  OR  badomen rgb set <z0> <z1> <z2> <z3>\n";
            return 2;
        }

        if (!hw.SetFourZoneColors(colors, err)) {
            if (args.size() == 3) {
                auto devs = EnumerateHidLightingDevices();
                const HidLightingDevice* target = nullptr;
                for (const auto& d : devs) {
                    if (d.is_lamp_array && !d.is_virtual_vhf && d.lamp_count > 0) { target = &d; break; }
                }
                if (!target) {
                    for (const auto& d : devs) {
                        if (d.is_lamp_array && d.lamp_count > 0) { target = &d; break; }
                    }
                }
                if (target) {
                    std::wstring herr;
                    const RgbColor& c = colors.zones[0];
                    if (SetLampArraySolidColor(*target, c.r, c.g, c.b, 255, herr)) {
                        std::wcout << L"Applied RGB color via USB HID LampArray (" << target->lamp_count
                                   << L" lamps): " << FormatHexColor(c) << L"\n";
                        return 0;
                    }
                }
            }
            std::wcerr << L"Error setting colors: " << err << L"\n";
            return 1;
        }
        BacklightState bl{};
        bool bl_on = true;
        uint8_t bl_pct = 100;
        if (hw.GetBacklight(bl, err)) {
            bl_pct = bl.brightness == 0 ? 100 : bl.brightness;
            if (!bl.enabled) hw.SetBacklight(true, bl_pct, err);
        }
        {
            AppConfig cfg{};
            LoadAppConfig(cfg);
            cfg.rgb_effect = RgbEffect::Static;
            cfg.zone_colors = colors;
            cfg.backlight_on = bl_on;
            cfg.backlight_brightness = bl_pct;
            SaveAppConfig(cfg);
        }
        std::wcout << L"Applied RGB colors: "
                   << FormatHexColor(colors.zones[0]) << L" "
                   << FormatHexColor(colors.zones[1]) << L" "
                   << FormatHexColor(colors.zones[2]) << L" "
                   << FormatHexColor(colors.zones[3]) << L"\n";
        return 0;
    }

    if (sub == L"zone") {
        if (args.size() != 4) {
            std::wcerr << L"Usage: badomen rgb zone <0|1|2|3|right|center|left|wasd> <#RRGGBB>\n";
            return 2;
        }
        size_t idx = 0;
        if (!ParseZoneIndex(args[2], idx)) {
            std::wcerr << L"Invalid zone '" << args[2] << L"'.\n";
            return 2;
        }
        RgbColor c{};
        if (!ParseHexColor(args[3], c)) {
            std::wcerr << L"Invalid hex color '" << args[3] << L"'.\n";
            return 2;
        }

        FourZoneColors colors{};
        if (!hw.GetFourZoneColors(colors, err)) {
            std::wcerr << L"Error reading current colors: " << err << L"\n";
            return 1;
        }
        colors.zones[idx] = c;
        if (!hw.SetFourZoneColors(colors, err)) {
            std::wcerr << L"Error writing colors: " << err << L"\n";
            return 1;
        }
        {
            AppConfig cfg{};
            LoadAppConfig(cfg);
            cfg.rgb_effect = RgbEffect::Static;
            cfg.zone_colors = colors;
            SaveAppConfig(cfg);
        }
        std::wcout << L"Set Zone " << idx << L" (" << ZoneDisplayName(idx)
                   << L") to " << FormatHexColor(c) << L"\n";
        return 0;
    }

    if (sub == L"on") {
        uint32_t level = 100;
        if (args.size() > 3) {
            std::wcerr << L"Usage: badomen rgb on [0-100]\n";
            return 2;
        }
        if (args.size() == 3) {
            if (!ParseUIntRange(args[2], 0, 100, level)) {
                std::wcerr << L"Invalid brightness '" << args[2] << L"'. Expected 0-100.\n";
                return 2;
            }
        } else {
            BacklightState cur{};
            if (hw.GetBacklight(cur, err) && cur.brightness > 0) level = cur.brightness;
        }
        if (level == 0) level = 100;
        if (!hw.SetBacklight(true, static_cast<uint8_t>(level), err)) {
            std::wcerr << L"Error enabling backlight: " << err << L"\n";
            return 1;
        }
        {
            AppConfig cfg{};
            LoadAppConfig(cfg);
            cfg.backlight_on = true;
            cfg.backlight_brightness = static_cast<uint8_t>(level);
            SaveAppConfig(cfg);
        }
        std::wcout << L"Keyboard backlight ON (" << level << L"%).\n";
        return 0;
    }

    if (sub == L"off") {
        uint8_t keep = 100;
        BacklightState cur{};
        if (hw.GetBacklight(cur, err) && cur.brightness > 0) keep = cur.brightness;
        if (!hw.SetBacklight(false, keep, err)) {
            std::wcerr << L"Error disabling backlight: " << err << L"\n";
            return 1;
        }
        {
            AppConfig cfg{};
            LoadAppConfig(cfg);
            cfg.backlight_on = false;
            cfg.backlight_brightness = keep;
            SaveAppConfig(cfg);
        }
        std::wcout << L"Keyboard backlight OFF.\n";
        return 0;
    }

    if (sub == L"brightness") {
        uint32_t level = 0;
        if (args.size() != 3 || !ParseUIntRange(args[2], 0, 100, level)) {
            std::wcerr << L"Usage: badomen rgb brightness <0-100>\n";
            return 2;
        }
        bool on = (level > 0);
        if (!hw.SetBacklight(on, on ? static_cast<uint8_t>(level) : 100, err)) {
            std::wcerr << L"Error setting brightness: " << err << L"\n";
            return 1;
        }
        {
            AppConfig cfg{};
            LoadAppConfig(cfg);
            cfg.backlight_on = on;
            cfg.backlight_brightness = static_cast<uint8_t>(level);
            SaveAppConfig(cfg);
        }
        std::wcout << L"Keyboard brightness set to " << level << L"%.\n";
        return 0;
    }

    if (sub == L"idle") {
        bool en = false;
        if (args.size() != 3 || !ParseOnOff(args[2], en)) {
            std::wcerr << L"Usage: badomen rgb idle <on|off>\n";
            return 2;
        }
        if (!hw.SetIdleBacklight(en, err)) {
            std::wcerr << L"Error setting idle backlight timeout: " << err << L"\n";
            return 1;
        }
        {
            AppConfig cfg{};
            LoadAppConfig(cfg);
            cfg.backlight_idle_off = en;
            SaveAppConfig(cfg);
        }
        std::wcout << L"BIOS backlight idle control set to " << (en ? L"ON" : L"OFF") << L".\n";
        return 0;
    }

    if (sub == L"preset") {
        if (args.size() != 3) {
            std::wcerr << L"Usage: badomen rgb preset <omen|red|cyan|white|cyber|vapor|matrix|off>\n";
            return 2;
        }
        std::wstring p = ToLower(args[2]);
        if (p == L"off") {
            if (!hw.SetBacklight(false, 100, err)) {
                std::wcerr << L"Error turning backlight off: " << err << L"\n";
                return 1;
            }
            AppConfig cfg{};
            LoadAppConfig(cfg);
            cfg.backlight_on = false;
            SaveAppConfig(cfg);
            std::wcout << L"Preset 'off' applied.\n";
            return 0;
        }
        FourZoneColors colors{};
        if (p == L"omen")        colors.zones = {{{255, 0, 0}, {15, 211, 250}, {132, 250, 15}, {250, 15, 132}}};
        else if (p == L"red")    colors.zones.fill({230, 16, 32});
        else if (p == L"cyan")   colors.zones.fill({0, 220, 255});
        else if (p == L"white")  colors.zones.fill({255, 255, 255});
        else if (p == L"cyber")  colors.zones = {{{255, 0, 128}, {140, 0, 255}, {0, 220, 255}, {255, 230, 0}}};
        else if (p == L"vapor")  colors.zones = {{{0, 240, 255}, {120, 90, 255}, {255, 60, 180}, {255, 180, 230}}};
        else if (p == L"matrix") colors.zones = {{{0, 140, 30}, {0, 200, 45}, {0, 255, 65}, {160, 255, 180}}};
        else {
            std::wcerr << L"Unknown preset '" << args[2] << L"'.\n";
            return 2;
        }
        if (!hw.SetFourZoneColors(colors, err)) {
            std::wcerr << L"Error applying preset: " << err << L"\n";
            return 1;
        }
        BacklightState bl{};
        uint8_t bl_pct = 100;
        if (hw.GetBacklight(bl, err)) {
            bl_pct = bl.brightness == 0 ? 100 : bl.brightness;
            if (!bl.enabled) hw.SetBacklight(true, bl_pct, err);
        }
        {
            AppConfig cfg{};
            LoadAppConfig(cfg);
            cfg.rgb_effect = RgbEffect::Static;
            cfg.zone_colors = colors;
            cfg.backlight_on = true;
            cfg.backlight_brightness = bl_pct;
            SaveAppConfig(cfg);
        }
        std::wcout << L"Preset '" << p << L"' applied.\n";
        return 0;
    }

    std::wcerr << L"Unknown rgb subcommand '" << args[1] << L"'.\n";
    return 2;
}

int CmdHub(const std::vector<std::wstring>& args) {
    if (args.size() < 2) {
        std::wcerr << L"Usage: badomen hub <status|disable|enable>\n";
        return 2;
    }
    std::wstring sub = ToLower(args[1]);
    if (sub == L"status") {
        OfficialHubStatus hs = QueryOfficialHubStatus();
        std::wcout << L"Official OMEN Gaming Hub & HP Services Status:\n";
        const wchar_t* state_str = L"Active";
        if (hs.IsEffectivelyDisabled()) {
            state_str = hs.disabled_by_badomen
                            ? L"Disabled (Boot-enforced; OMEN Key & Fn+P free for BadOmen)"
                            : L"Inactive / Not installed (Boot enforce off)";
        }
        std::wcout << L"  State         : " << state_str << L"\n";
        std::wcout << L"  Boot Enforce  : " << (hs.disabled_by_badomen ? L"Enabled (config.ini)" : L"Off") << L"\n";
        std::wcout << L"  Processes     : " << hs.running_processes << L" running";
        if (!hs.running_proc_names.empty()) {
            std::wcout << L" (";
            for (size_t i = 0; i < hs.running_proc_names.size(); ++i) {
                if (i > 0) std::wcout << L", ";
                std::wcout << hs.running_proc_names[i];
            }
            std::wcout << L")";
        }
        std::wcout << L"\n";
        std::wcout << L"  HP Services   : " << hs.disabled_hp_services << L"/" << hs.total_hp_services
                   << L" disabled (" << hs.running_hp_services << L" running, "
                   << hs.enabled_hp_services << L" enabled)";
        if (!hs.active_service_names.empty()) {
            std::wcout << L" [Active: ";
            for (size_t i = 0; i < hs.active_service_names.size(); ++i) {
                if (i > 0) std::wcout << L", ";
                std::wcout << hs.active_service_names[i];
            }
            std::wcout << L"]";
        }
        std::wcout << L"\n";
        std::wcout << L"  Sched Tasks   : " << hs.enabled_tasks << L" enabled, " << hs.disabled_tasks << L" disabled\n";
        std::wcout << L"  UWP Bg Tasks  : " << (hs.uwp_bg_active ? L"Active (can respawn on logon)" : L"Blocked") << L"\n";
        return 0;
    }
    std::wstring err;
    if (sub == L"disable") {
        if (!DisableOfficialOmenHub(err)) {
            std::wcerr << L"Error: " << err << L"\n";
            return 1;
        }
        std::wcout << L"Official OMEN Hub & HP services cleanly disabled (enforced on boot; reversible via 'badomen hub enable').\n";
        return 0;
    }
    if (sub == L"enable" || sub == L"restore") {
        if (!RestoreOfficialOmenHub(err)) {
            std::wcerr << L"Error: " << err << L"\n";
            return 1;
        }
        std::wcout << L"Official OMEN Hub & HP services cleanly restored.\n";
        return 0;
    }
    std::wcerr << L"Unknown hub subcommand '" << args[1] << L"'. Use: status, disable, enable.\n";
    return 2;
}

int CmdMonitor(const std::vector<std::wstring>& args) {
    if (args.size() < 2) {
        std::wcerr << L"Usage: badomen monitor <list|brightness|contrast|input|preset> ...\n";
        return 2;
    }
    std::wstring sub = ToLower(args[1]);
    if (sub == L"list" || sub == L"get") {
        auto mons = EnumerateExternalMonitors();
        if (mons.empty()) {
            std::wcout << L"No DDC/CI external monitors detected.\n";
            return 0;
        }
        for (const auto& m : mons) {
            std::wcout << L"[" << m.index << L"] " << m.description << L" (" << m.device_name << L")";
            if (m.width > 0) {
                std::wcout << L"  " << m.width << L"x" << m.height << L"@" << m.refresh_hz << L"Hz";
            }
            std::wcout << L"\n";
            if (m.has_brightness) std::wcout << L"    Brightness : " << m.brightness << L"%\n";
            if (m.has_contrast)   std::wcout << L"    Contrast   : " << m.contrast << L"%\n";
            if (m.has_input)      std::wcout << L"    Input      : " << MonitorInputName(m.input_code) << L"\n";
            if (m.has_preset)     std::wcout << L"    Preset     : " << MonitorColorPresetName(m.preset_code) << L"\n";
        }
        return 0;
    }

    if (sub != L"brightness" && sub != L"contrast" && sub != L"input" && sub != L"preset") {
        std::wcerr << L"Unknown monitor subcommand '" << args[1] << L"'.\n";
        return 2;
    }

    uint32_t idx = 0;
    if (args.size() != 4 || !ParseUIntRange(args[2], 0, 15, idx)) {
        std::wcerr << L"Usage: badomen monitor " << sub << L" <index> <value>\n";
        return 2;
    }
    std::wstring err;
    if (sub == L"brightness") {
        uint32_t pct = 0;
        if (!ParseUIntRange(args[3], 0, 100, pct)) {
            std::wcerr << L"Brightness must be 0-100.\n";
            return 2;
        }
        if (!SetExternalMonitorBrightness(idx, pct, err)) {
            std::wcerr << L"Error: " << err << L"\n";
            return 1;
        }
        std::wcout << L"Monitor [" << idx << L"] brightness set to " << pct << L"%.\n";
        return 0;
    }
    if (sub == L"contrast") {
        uint32_t pct = 0;
        if (!ParseUIntRange(args[3], 0, 100, pct)) {
            std::wcerr << L"Contrast must be 0-100.\n";
            return 2;
        }
        if (!SetExternalMonitorContrast(idx, pct, err)) {
            std::wcerr << L"Error: " << err << L"\n";
            return 1;
        }
        std::wcout << L"Monitor [" << idx << L"] contrast set to " << pct << L"%.\n";
        return 0;
    }
    if (sub == L"input") {
        uint8_t code = 0;
        if (!ParseMonitorInput(args[3], code)) {
            std::wcerr << L"Unknown input '" << args[3] << L"'. Use: dp1|dp2|hdmi1|hdmi2|usbc.\n";
            return 2;
        }
        if (!SetExternalMonitorVcp(idx, vcp::kInputSource, code, err)) {
            std::wcerr << L"Error: " << err << L"\n";
            return 1;
        }
        std::wcout << L"Monitor [" << idx << L"] input switched to " << MonitorInputName(code) << L".\n";
        return 0;
    }
    if (sub == L"preset") {
        uint8_t code = 0;
        if (!ParseMonitorColorPreset(args[3], code)) {
            std::wcerr << L"Unknown preset '" << args[3] << L"'. Use: srgb|warm|neutral|cool|user.\n";
            return 2;
        }
        if (!SetExternalMonitorVcp(idx, vcp::kColorPreset, code, err)) {
            std::wcerr << L"Error: " << err << L"\n";
            return 1;
        }
        std::wcout << L"Monitor [" << idx << L"] color preset set to " << MonitorColorPresetName(code) << L".\n";
        return 0;
    }
    std::wcerr << L"Unknown monitor subcommand '" << args[1] << L"'.\n";
    return 2;
}

int CmdPowerLimit(const std::vector<std::wstring>& args) {
    if (args.size() < 2) {
        std::wcerr << L"Usage: badomen powerlimit <set <pl1> <pl2> [pl4] [icc] | reset>\n";
        return 2;
    }
    HpWmiBios bios;
    if (!ConnectBiosOrExplain(bios)) return 1;
    OmenHardware hw(bios);
    SystemInfo sys{};
    std::wstring err;
    QuerySystemInfo(sys, err);
    SystemDesignData design{};
    hw.GetSystemDesignData(design, sys.baseboard_product, err);

    std::wstring sub = ToLower(args[1]);
    if (sub == L"reset") {
        if (!hw.SetThermalProfile(ThermalProfile::Balanced, design.thermal_policy_version, true, err)) {
            std::wcerr << L"Error resetting stock power limits: " << err << L"\n";
            return 1;
        }
        std::wcout << L"Stock BIOS power limits reloaded (Balanced profile).\n";
        return 0;
    }
    if (sub == L"set" && args.size() >= 4 && args.size() <= 6) {
        uint32_t pl1 = 0, pl2 = 0, pl4 = 0, icc = 0;
        if (!ParseUIntRange(args[2], 15, 250, pl1) || !ParseUIntRange(args[3], 25, 254, pl2)) {
            std::wcerr << L"Invalid PL1/PL2 watts (PL1: 15-250, PL2: 25-254).\n";
            return 2;
        }
        bool has_pl4 = false;
        if (args.size() >= 5) {
            if (!ParseUIntRange(args[4], 60, 300, pl4)) {
                std::wcerr << L"Invalid PL4 watts '" << args[4] << L"' (expected 60-300).\n";
                return 2;
            }
            has_pl4 = true;
        }
        bool has_icc = false;
        if (args.size() >= 6) {
            if (!ParseUIntRange(args[5], 60, 240, icc)) {
                std::wcerr << L"Invalid IccMax amps '" << args[5] << L"' (expected 60-240).\n";
                return 2;
            }
            has_icc = true;
        }

        BiosPowerLimits lim{};
        lim.pl1_watts = static_cast<uint16_t>(pl1);
        lim.pl2_watts = static_cast<uint16_t>(pl2);
        lim.pl4_watts = has_pl4 ? static_cast<uint16_t>(pl4) : 140;
        lim.icc_max_amps = has_icc ? static_cast<uint16_t>(icc) : 140;
        SanitizeBiosPowerLimits(lim, design.shipping_adapter_watts, design.two_byte_power_limit_supported);

        if (!hw.SetCpuPowerLimits(lim.pl1_watts, lim.pl2_watts, design.two_byte_power_limit_supported,
                                  err, IsIntelCpuName(sys.cpu_name))) {
            std::wcerr << L"Error setting PL1/PL2: " << err << L"\n";
            return 1;
        }
        if (has_pl4 && !hw.SetCpuPl4(lim.pl4_watts, design.two_byte_power_limit_supported, err)) {
            std::wcerr << L"Warning: PL4 write failed: " << err << L"\n";
        }
        if (has_icc && !hw.SetCpuIccMax(lim.icc_max_amps, err)) {
            std::wcerr << L"Warning: IccMax write failed: " << err << L"\n";
        }
        std::wcout << L"Applied BIOS CPU power limits: PL1=" << lim.pl1_watts << L"W, PL2=" << lim.pl2_watts << L"W";
        if (has_pl4) std::wcout << L", PL4=" << lim.pl4_watts << L"W";
        if (has_icc) std::wcout << L", IccMax=" << lim.icc_max_amps << L"A";
        std::wcout << L".\n";
        return 0;
    }
    std::wcerr << L"Usage: badomen powerlimit <set <pl1> <pl2> [pl4] [icc] | reset>\n";
    return 2;
}

int CmdCleanCreek(const std::vector<std::wstring>& args) {
    HpWmiBios bios;
    if (!ConnectBiosOrExplain(bios)) return 1;
    OmenHardware hw(bios);
    SystemInfo sys{};
    std::wstring err;
    QuerySystemInfo(sys, err);

    // Query only the BIOS descriptors needed by CleanCreek (avoids full 12-call ProbeCapabilities).
    SystemDesignData design{};
    hw.GetSystemDesignData(design, sys.baseboard_product, err);
    uint8_t fan_count = 0;
    bool ocp = false, otp = false;
    hw.GetFanCountAndProtection(fan_count, ocp, otp, err);
    std::vector<FanRole> roles;
    bool clean_creek_supported = false;
    uint16_t clean_creek_fan_mask = 0;
    hw.GetFanRoles(roles, clean_creek_supported, err, &clean_creek_fan_mask);
    if (fan_count == 0 && !roles.empty()) fan_count = static_cast<uint8_t>(roles.size());
    bool legacy_clean_creek_supported = false;
    hw.IsLegacyCleanCreekSupported(legacy_clean_creek_supported, err);

    AppConfig cfg{};
    LoadAppConfig(cfg);
    ThermalProfile restore_profile = cfg.thermal_profile;
    std::wstring sub = L"status";
    for (size_t i = 1; i < args.size(); ++i) {
        std::wstring a = ToLower(args[i]);
        if (a == L"--profile") {
            if (i + 1 >= args.size() || !ParseThermalProfile(args[++i], restore_profile)) {
                std::wcerr << L"Invalid or missing --profile value. Use: eco|cool|quiet|balanced|performance|unleashed.\n";
                return 2;
            }
        } else if (a == L"status" || a == L"start" || a == L"stop") {
            sub = a;
        } else {
            std::wcerr << L"Unknown option '" << args[i] << L"'. Usage: badomen cleancreek [status|start|stop] [--profile <mode>]\n";
            return 2;
        }
    }

    if (sub == L"status") {
        std::wcout << L"CleanCreek Reverse-Fan Support:\n";
        std::wcout << L"  Modern Reverse-Fan : ";
        if (clean_creek_supported) {
            std::wcout << L"Yes (mask 0x" << std::hex << std::uppercase
                       << static_cast<int>(clean_creek_fan_mask) << std::dec << L")\n";
        } else {
            std::wcout << L"No\n";
        }
        std::wcout << L"  Legacy CleanCreek  : " << (legacy_clean_creek_supported ? L"Yes" : L"No") << L"\n";
        std::wcout << L"  Interrupted Cycle  : " << (GetCleanCreekDirtyFlag() ? L"YES (run 'badomen cleancreek stop')" : L"No") << L"\n";
        std::wcout << L"  Restore Profile    : " << ThermalProfileName(restore_profile) << L"\n";
        return 0;
    }
    if (sub == L"stop") {
        if (clean_creek_supported) {
            if (!hw.StopModernCleanCreek(fan_count, clean_creek_fan_mask,
                                         restore_profile, design.thermal_policy_version, err)) {
                std::wcerr << L"Error stopping CleanCreek: " << err << L"\n";
                return 1;
            }
        }
        SetCleanCreekDirtyFlag(false);
        std::wcout << L"CleanCreek stopped and BIOS Auto restored (" << ThermalProfileName(restore_profile) << L").\n";
        return 0;
    }
    if (sub == L"start") {
        if (!clean_creek_supported && !legacy_clean_creek_supported) {
            std::wcerr << L"CleanCreek reverse-fan cleaning is not supported by this BIOS.\n";
            return 1;
        }
        CpuUsageSampler cpu;
        AcpiThermalMonitor acpi_temp;
        NvmlMonitor nvml;
        SystemTelemetry tel = PollSystemTelemetry(cpu, nvml, &acpi_temp);
        BiosSensors bs = hw.GetBiosSensors();
        auto active_ir = [&](const BiosSensors& s) -> int {
            return design.use_board_sensor_as_ir ? s.ambient_temp_c : s.ir_temp_c;
        };
        std::wstring reason;
        if (!CheckCleanCreekSafety(tel.on_ac_power, tel.cpu_temp_c,
                                   tel.nv.available ? tel.nv.temp_c : -1, active_ir(bs), reason)) {
            std::wcerr << L"Safety check blocked CleanCreek: " << reason << L"\n";
            return 1;
        }
        if (clean_creek_supported) {
            SetCleanCreekDirtyFlag(true);
            if (!hw.StartModernCleanCreek(fan_count, clean_creek_fan_mask, 30, err)) {
                SetCleanCreekDirtyFlag(false);
                std::wcerr << L"Error starting CleanCreek: " << err << L"\n";
                return 1;
            }
            g_stop_requested.store(false);
            SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);
            std::wcout << L"CleanCreek reverse-fan cleaning active for 15s (Ctrl+C to abort; will restore "
                       << ThermalProfileName(restore_profile) << L")...\n";
            bool aborted = false;
            for (int tick = 0; tick < 60 && !g_stop_requested.load(); ++tick) {
                Sleep(250);
                if ((tick % 4) == 3 && !g_stop_requested.load()) {
                    tel = PollSystemTelemetry(cpu, nvml, &acpi_temp);
                    bs = hw.GetBiosSensors();
                    if (!CheckCleanCreekSafety(tel.on_ac_power, tel.cpu_temp_c,
                                               tel.nv.available ? tel.nv.temp_c : -1, active_ir(bs), reason)) {
                        std::wcerr << L"Safety abort: " << reason << L"\n";
                        aborted = true;
                        break;
                    }
                }
            }
            if (g_stop_requested.load()) aborted = true;
            if (!hw.StopModernCleanCreek(fan_count, clean_creek_fan_mask,
                                         restore_profile, design.thermal_policy_version, err)) {
                std::wcerr << L"Warning: failed to stop CleanCreek cleanly: " << err << L"\n";
                return 1;
            }
            SetCleanCreekDirtyFlag(false);
            std::wcout << (aborted ? L"CleanCreek stopped early" : L"CleanCreek complete")
                       << L". Fans restored to BIOS Auto (" << ThermalProfileName(restore_profile) << L").\n";
            return 0;
        }
        if (!hw.TriggerLegacyCleanCreek(err)) {
            std::wcerr << L"Error triggering legacy CleanCreek: " << err << L"\n";
            return 1;
        }
        std::wcout << L"Legacy CleanCreek triggered in BIOS.\n";
        return 0;
    }
    std::wcerr << L"Usage: badomen cleancreek [status|start|stop] [--profile <mode>]\n";
    return 2;
}

int CmdLoadLine(const std::vector<std::wstring>& args) {
    if (args.size() < 2) {
        std::wcerr << L"Usage: badomen llc get | set <level|default>\n";
        return 2;
    }
    SystemInfo sys{};
    std::wstring err;
    QuerySystemInfo(sys, err);
    HpWmiBios bios;
    if (!ConnectBiosOrExplain(bios)) return 1;
    OmenHardware hw(bios);

    SystemDesignData design{};
    hw.GetSystemDesignData(design, sys.baseboard_product, err);
    if (design.load_line_levels == 0 || design.default_load_line == 0) {
        std::wcerr << L"BIOS CPU Load-Line Calibration is not advertised in SystemDesignData[9] on this device.\n";
        return 1;
    }

    std::wstring sub = ToLower(args[1]);
    if (sub == L"get") {
        uint8_t level = 0;
        if (!hw.GetLoadLine(level, err)) {
            std::wcerr << L"Error reading Load-Line Calibration: " << err << L"\n";
            return 1;
        }
        std::wcout << L"BIOS CPU Load-Line Calibration : Level " << static_cast<int>(level)
                   << L" / " << static_cast<int>(design.load_line_levels)
                   << L" (BIOS default " << static_cast<int>(design.default_load_line) << L")\n";
        return 0;
    }
    if (sub == L"set") {
        if (args.size() < 3) {
            std::wcerr << L"Usage: badomen llc set <1-" << static_cast<int>(design.load_line_levels)
                       << L"|default>\n";
            return 2;
        }
        uint32_t lvl = 0;
        if (ToLower(args[2]) == L"default" || ToLower(args[2]) == L"reset") {
            lvl = design.default_load_line;
        } else if (!ParseUIntRange(args[2], 1, design.load_line_levels, lvl)) {
            std::wcerr << L"Load-Line level must be 1.." << static_cast<int>(design.load_line_levels)
                       << L" or 'default'.\n";
            return 2;
        }
        if (!hw.SetLoadLine(static_cast<uint8_t>(lvl), design.load_line_levels, err)) {
            std::wcerr << L"Error setting Load-Line Calibration: " << err << L"\n";
            return 1;
        }
        std::wcout << L"BIOS CPU Load-Line Calibration set to Level " << lvl << L".\n";
        return 0;
    }
    std::wcerr << L"Usage: badomen llc get | set <level|default>\n";
    return 2;
}

int CmdXmp() {
    SystemInfo sys{};
    std::wstring err;
    QuerySystemInfo(sys, err);
    if (!sys.memory_modules.empty()) {
        std::wcout << L"Installed DIMMs (" << sys.memory_modules.size() << L"):\n";
        for (const auto& m : sys.memory_modules) {
            std::wcout << L"  " << m.slot << L" : " << (m.capacity_mb / 1024ULL) << L" GB "
                       << m.memory_type << L" @ " << m.speed_mhz << L" MT/s ("
                       << m.manufacturer << L" " << m.part_number << L")\n";
        }
    }
    HpWmiBios bios;
    if (!ConnectBiosOrExplain(bios)) return 1;
    OmenHardware hw(bios);
    MemoryXmpInfo xmp{};
    if (!hw.GetMemoryXmpInfo(xmp, err)) {
        std::wcout << L"BIOS Memory XMP (0x20008/0x18) : Not advertised or unsupported on this device.\n";
        return 0;
    }
    std::wcout << L"BIOS Memory XMP (0x20008/0x18):\n";
    std::wcout << L"  Mode Index   : " << static_cast<int>(xmp.mode_index) << L"\n";
    std::wcout << L"  HP Certified : " << (xmp.hp_certified ? L"Yes" : L"No") << L"\n";
    if (!xmp.speeds_mhz.empty()) {
        std::wcout << L"  XMP Speeds   :";
        for (uint16_t s : xmp.speeds_mhz) std::wcout << L" " << s << L" MHz";
        std::wcout << L"\n";
    }
    return 0;
}

int CmdOptimize(const std::vector<std::wstring>& args) {
    if (args.size() < 2) {
        std::wcerr << L"Usage: badomen optimize scan [categories...]\n"
                   << L"       badomen optimize clean [default|all|categories...]\n"
                   << L"       badomen optimize ram\n"
                   << L"Categories: wintemp, winlogs, hpjunk, browsers, launchers, shaders, recycle\n";
        return 2;
    }

    std::wstring sub = ToLower(args[1]);
    if (sub == L"ram" || sub == L"memory" || sub == L"boost") {
        auto r = BoostMemoryFast();
        std::wcout << L"RAM Boost complete in " << r.elapsed_ms << L" ms:\n";
        std::wcout << L"  Available RAM  : " << r.avail_before_mb << L" MB -> " << r.avail_after_mb
                   << L" MB (" << (r.freed_mb >= 0 ? L"+" : L"") << r.freed_mb << L" MB)\n";
        std::wcout << L"  Standby List   : " << (r.standby_purged ? L"Purged" : L"Skipped (Admin required)") << L"\n";
        std::wcout << L"  File Cache     : " << (r.file_cache_flushed ? L"Flushed" : L"Skipped (Admin required)") << L"\n";
        std::wcout << L"  Processes      : " << r.trimmed_procs << L" trimmed, " << r.skipped_procs << L" protected/skipped\n";
        return 0;
    }

    auto parse_mask = [&](uint32_t default_mask) -> uint32_t {
        if (args.size() < 3) return default_mask;
        uint32_t mask = 0;
        for (size_t i = 2; i < args.size(); ++i) {
            std::wstring tok = ToLower(args[i]);
            if (tok == L"all") { mask = kAllCleanMask; continue; }
            if (tok == L"default" || tok == L"safe") { mask |= kDefaultCleanMask; continue; }
            CleanCategory cat = CleanCategory::WinTemp;
            if (!ParseCleanCategoryKey(tok, cat)) {
                std::wcerr << L"Unknown category '" << args[i]
                           << L"'. Valid: wintemp, winlogs, hpjunk, browsers, launchers, shaders, recycle\n";
                return 0xFFFFFFFFu;
            }
            mask |= (1u << static_cast<uint32_t>(cat));
        }
        return mask;
    };

    if (sub == L"scan") {
        uint32_t mask = parse_mask(kAllCleanMask);
        if (mask == 0xFFFFFFFFu) return 2;
        auto sum = ScanOptimizerTargets(mask);
        std::wcout << L"Optimizer Scan (" << sum.elapsed_ms << L" ms):\n";
        for (size_t i = 0; i < kCleanCategoryCount; ++i) {
            if ((mask & (1u << i)) == 0) continue;
            const auto& meta = GetCleanCategoryMeta(static_cast<CleanCategory>(i));
            const auto& cr = sum.categories[i];
            std::wcout << L"  " << std::left << std::setw(24) << meta.name << std::right
                       << std::setw(10) << FormatBytesHuman(cr.bytes)
                       << L"  (" << cr.files << L" files, " << cr.elapsed_ms << L" ms)\n";
        }
        std::wcout << L"Total reclaimable : " << FormatBytesHuman(sum.total_bytes)
                   << L" (" << sum.total_files << L" files)\n";
        return 0;
    }

    if (sub == L"clean") {
        uint32_t mask = parse_mask(kDefaultCleanMask);
        if (mask == 0xFFFFFFFFu) return 2;
        auto sum = CleanOptimizerTargets(mask);
        std::wcout << L"Optimizer Clean (" << sum.elapsed_ms << L" ms):\n";
        for (size_t i = 0; i < kCleanCategoryCount; ++i) {
            if ((mask & (1u << i)) == 0) continue;
            const auto& meta = GetCleanCategoryMeta(static_cast<CleanCategory>(i));
            const auto& cr = sum.categories[i];
            std::wcout << L"  " << std::left << std::setw(24) << meta.name << std::right
                       << std::setw(10) << FormatBytesHuman(cr.freed_bytes)
                       << L" freed (" << cr.deleted_files << L" deleted, " << cr.skipped_files << L" locked)\n";
        }
        std::wcout << L"Total freed : " << FormatBytesHuman(sum.total_freed_bytes)
                   << L" (" << sum.total_deleted_files << L" deleted, "
                   << sum.total_skipped_files << L" locked/skipped)\n";
        return 0;
    }

    std::wcerr << L"Unknown optimize subcommand '" << args[1] << L"'. Use: scan, clean, ram.\n";
    return 2;
}

}  // namespace

int wmain(int argc, wchar_t* argv[]) {
    ComScope com(COINIT_MULTITHREADED);
    if (FAILED(com.Result())) {
        std::wcerr << L"COM initialization failed: " << FormatHResult(com.Result()) << L"\n";
        return 1;
    }

    if (argc < 2) {
        PrintUsage();
        return 0;
    }

    std::vector<std::wstring> args;
    for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);

    std::wstring cmd = ToLower(args[0]);
    if (cmd == L"-h" || cmd == L"--help" || cmd == L"help") { PrintUsage(); return 0; }
    if (cmd == L"-v" || cmd == L"--version" || cmd == L"version") {
        std::wcout << kAppName << L" " << kAppVersion << L" (Build " << GetAppBuildId() << L") by " << kAuthorName << L"\n";
        return 0;
    }
    if (cmd == L"info") return CmdInfoOrStatus(false);
    if (cmd == L"status") return CmdInfoOrStatus(true);
    if (cmd == L"hub") return CmdHub(args);
    if (cmd == L"probe") return CmdProbe();
    if (cmd == L"sensors" || cmd == L"telemetry") return CmdSensors();
    if (cmd == L"perf" || cmd == L"performance" || cmd == L"thermal") return CmdPerf(args);
    if (cmd == L"fan" || cmd == L"fans") return CmdFan(args);
    if (cmd == L"gpu") return CmdGpu(args);
    if (cmd == L"gpupower" || cmd == L"tgp") return CmdGpuPower(args);
    if (cmd == L"rgb" || cmd == L"kb" || cmd == L"keyboard") return CmdRgb(args);
    if (cmd == L"hid") return CmdHid(args);
    if (cmd == L"display" || cmd == L"hz" || cmd == L"refresh") return CmdDisplay(args);
    if (cmd == L"monitor" || cmd == L"monitors" || cmd == L"ddc") return CmdMonitor(args);
    if (cmd == L"powerlimit" || cmd == L"pl" || cmd == L"tdp") return CmdPowerLimit(args);
    if (cmd == L"llc" || cmd == L"loadline") return CmdLoadLine(args);
    if (cmd == L"xmp" || cmd == L"memxmp") return CmdXmp();
    if (cmd == L"cleancreek" || cmd == L"dust") return CmdCleanCreek(args);
    if (cmd == L"optimize" || cmd == L"clean" || cmd == L"booster") return CmdOptimize(args);
    if (cmd == L"power" || cmd == L"winpower") return CmdPower(args);
    if (cmd == L"watch" || cmd == L"omenkey") return CmdWatch(args);

    std::wcerr << L"Unknown command '" << args[0] << L"'. Run 'badomen --help' for usage.\n";
    return 2;
}
