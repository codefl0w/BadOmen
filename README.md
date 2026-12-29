# BadOmen (Slop README, will fix later don't judge me all that much just yet)

Lightweight, generic native C++20 replacement for HP OMEN Gaming Hub for **HP OMEN** and **HP Victus** laptops.  
No WebView2, no Electron, no .NET runtime, no telemetry, and no custom kernel drivers.

- **Binary size**: ~350–450 KB (`build\badomen.exe` CLI / `build\badomen-gui.exe` lightweight GDI+ 32-bit ARGB resident tray GUI)
- **RAM & thread footprint**: **~6-8 MB** Private Working Set (Task Manager Memory) and **~9 threads** while UI open (with live NVIDIA `nvml.dll` GPU telemetry and Floating Vitals HUD; **< 1 MB** resident in the system tray - roughly **100x lighter** than OMEN Gaming Hub's **700+ MB** idle footprint)
- **Non-blocking multi-threaded architecture**: UI thread runs zero WMI/BIOS/NVML/HID/`schtasks.exe` calls; dedicated async `HardwareWorker` thread + blocking `hpqBEvnt` `BiosEventWorker` thread with cached WMI method handles and smart off-tab BIOS polling throttling

---

## Generic Cross-Device Architecture (OMEN & Victus)

Rather than hardcoding a single laptop model, BadOmen discovers capabilities at runtime using standard Windows interfaces:

1. **HP ACPI BIOS WMI (`root\wmi` -> `hpqBIntM`)**: Dynamically enumerates `hpqBIntM` and queries `SystemDesignData` (`0x20008 / 0x28`), `GetNumOfFan`, `GetFanType`, `GetFanTable`, `GetKeyboardType`, and legacy fallbacks to adapt automatically across:
   - **Thermal Policy V0 (legacy 2018–2020 OMEN/Victus)** and **V1 (modern 2021–2026+ OMEN/Victus)**
   - **1-fan, 2-fan, and 3-fan** laptops (reading each model's exact RPM/dB step table straight from BIOS)
   - **Modern and legacy GPU MUX Switchers** (`UMA`, `Hybrid`, `Discrete`, `Optimus/DDS`)
   - **4-Zone RGB** (OMEN / Victus 16), **1-Zone RGB** (Victus 15/16), and **legacy 4-Zone** (`0x20009 / 0x01`) keyboards
2. **HP BIOS Hardware Events (`root\wmi` -> `hpqBEvnt`)**: Subscribes to native ACPI hotkey events for the **OMEN Key** (`EventID=29, EventData=0x21A5`), **Fn+P** (`27 / 7`), and **Fn+F4** (`13 / 0..1`).
3. **Standard USB-IF HID LampArray (`UsagePage 0x59, Usage 0x01`)**: Enumerates and controls modern per-key / LampArray RGB keyboards via `hid.dll` + `setupapi.dll` (**no Admin needed**).
4. **Standard OS & GPU APIs (no Admin needed)**:
   - **NVIDIA NVML** (dynamically loads `nvml.dll`): GPU temp, utilization, power draw (W), VRAM usage
   - **Win32 & ACPI Telemetry**: CPU %, driverless ACPI CPU temperature (`pdh.dll` `\Thermal Zone Information(*)\High Precision Temperature` via `PdhAddEnglishCounterW` on any Windows UI language), RAM usage, Battery % & AC/DC state
   - **Display Refresh Rate Switching** (`EnumDisplaySettingsExW` / `ChangeDisplaySettingsExW`)
   - **Windows Power Mode Overlay** (`powrprof.dll`: Best Power Efficiency / Balanced / Best Performance)
5. **`root\hp\instrumentedBIOS` (`HP_BIOSSetting`)**: Optional diagnostic probe for HP models exposing enterprise BIOS settings.

---

## Verified HP OMEN / Victus BIOS WMI Protocol (`root\wmi` -> `hpqBIntM`)

> **Full Reverse-Engineered API Specification**: See [docs/README.md](docs/README.md) for the complete standalone reference covering the [WMI transport](docs/wmi-transport.md), [all BIOS WMI commands](docs/bios-commands.md), [WMI & USB HID LampArray lighting](docs/lighting.md), [BIOS hotkey events & official Hub control](docs/events-and-hub.md), and [driverless OS/GPU/DDC-CI APIs](docs/system-apis.md).

Input class: `hpqBDataIn` (`Sign = "SECU"`, `Command`, `CommandType`, `Size` in `{0, 4, 128, 1024, 4096}`, `hpqBData`).  
Methods: `hpqBIOSInt0`, `hpqBIOSInt4`, `hpqBIOSInt128`, `hpqBIOSInt1024`, `hpqBIOSInt4096`. `OutData.rwReturnCode == 0` means success.

| Feature | Command | CommandType | In Size | Out Method | Payload / Meaning |
|---|---|---|---|---|---|
| System Design Data | `0x20008` | `0x28` (40) | `4` | `hpqBIOSInt128` | `[0..1]` PSU watts (LE), `[3]` ThermalVer (`0`=V0, `1`=V1), `[4]` flags (`bit0`=SWFan, `bit1`=Extreme, `bit2`=ExtremeUnlock), `[7]` GPU MUX bitmask (`1`=UMA, `2`=Hybrid, `4`=Discrete, `8`=DDS) |
| Set Thermal Profile | `0x20008` | `0x1A` (26) | `4` | `hpqBIOSInt4` | `{0xFF, mode, fanControlByBios, 0}`. V0: `0x00`=Bal/Eco, `0x01`=Perf, `0x02`=Cool, `0x03`=Quiet. V1: `0x30`=Bal/Eco, `0x31`=Perf, `0x50`=Cool/Quiet. Both V0/V1: `0x04` (`L8`) = Unleashed / Extreme |
| Fan Count & OCP/OTP | `0x20008` | `0x10` (16) | `4` | `hpqBIOSInt4` | `[0]` fan count, `[1]` protection flags (`bit0`=OCP, `bit1`=OTP) |
| Fan Types & CleanCreek | `0x20008` | `0x2C` (44) | `4` | `hpqBIOSInt128` | `[0..3]` 4-bit fan role nibbles (`1`=CPU, `2`=GPU, `6`=VRM), `[8..9]` reverse-fan capability bits |
| Live Fan Speeds | `0x20008` | `0x2D` (45) | `4` | `hpqBIOSInt128` | `[i] * 100` = Fan `i` RPM (0-terminated) |
| Set Manual Fan Levels | `0x20008` | `0x2E` (46) | `128` | `hpqBIOSInt4` | `[0..2]` target fan speeds in 100-RPM units (refresh <120s for BIOS watchdog; `{0,0}` resets) |
| BIOS Fan Step Table | `0x20008` | `0x2F` (47) | `4` | `hpqBIOSInt128` | `[0]` numFans; from `[2]`, repeating `(fan1..fanN, acousticDb)` tuples until all-zero |
| Get / Set Max Fan | `0x20008` | `0x26` / `0x27` | `4` | `hpqBIOSInt4` | `[0]`: `0`=Off, `1`=On |
| Get / Set GPU Power | `0x20008` | `0x21` / `0x22` | `4` | `hpqBIOSInt4` | `{cTGP, ppab (Dynamic Boost), dState (1..5), gps}` |
| BIOS Temp Sensors | `0x20008` | `0x23` (35) | `4` | `hpqBIOSInt4` | `in[0]`: `0`=IR/Skin, `1`=Ambient, `2`=PCH, `3`=VRM, `4`=NB Ambient -> `out[0]` deg C |
| Power Data (PL4/TDP) | `0x20008` | `0x2A` (42) | `0` | `hpqBIOSInt128` | `[6]` PL4 watts, `[7]` Concurrent TDP watts |
| Set Power Limits (1-Byte) | `0x20008` | `0x29` (41) | `4` | `hpqBIOSInt4` | `{pl2, pl1, pl4, concurrentTdp}` (`0xFF` leaves field unchanged) |
| Set Power Limits / IccMax (2-Byte) | `0x20008` | `0x37` (55) | `128` | `hpqBIOSInt4` | `PL1/PL2/PL4`: `[0]=0x20`, `[2..3]=PL4 LE`, `[6..7]=PL2 LE`, `[10..11]=PL1 LE`; `IccMax`: `[0..1]={0x00, 0x0F}`, `[2..3]=Amps LE` |
| CleanCreek Reverse Fan | `0x20008` / `0x02` | `0x2E` / `0x2C` | `128` / `4` | `hpqBIOSInt4` | Modern: `0x20008/0x2E` with `0x80 | speed` (`0x7F` stops); Legacy: `0x01/0x02 0x2C` bit 1 on `byte[3]` |
| Thermal Throttling | `0x20008` | `0x35` (53) | `4` | `hpqBIOSInt128` | `in={0,4,0,0}` -> `out[0] != 0` throttling active |
| Backlight Idle Control | `0x20008` | `0x31` (49) | `4` | `hpqBIOSInt4` | `in[0]`: `0`=Off, `1`=On |
| Keyboard Lighting Type | `0x20008` | `0x2B` (43) | `0` | `hpqBIOSInt4` | `0`=None, `1/2`=4-Zone, `3`=Per-Key, `4/5`=1-Zone (Victus), `6/7`=4-Zone MCU |
| Legacy Lighting Probe | `0x20009` | `0x01` (1) | `0` | `hpqBIOSInt128` | `out[0] & 1` (2018–2020 OMEN fallback) |
| Get / Set RGB Colors | `0x20009` | `0x02` / `0x03` | `4` / `128` | `hpqBIOSInt128` / `4` | 128-byte RMW buffer; RGB triplets at offset `25`: Z0=`25..27` (Right / 1-Zone), Z1=`28..30` (Center), Z2=`31..33` (Left), Z3=`34..36` (WASD) |
| Get / Set Backlight | `0x20009` | `0x04` / `0x05` | `4` | `hpqBIOSInt128` / `4` | `byte[0]`: bit 7 (`0x80`)=ON/OFF, bits `0..6`=brightness `0..100` (`0xE4`=ON 100%, `0x64`=OFF) |
| Get / Set GPU MUX | `0x00001` / `2` | `0x52` (82) | `0` / `4` | `hpqBIOSInt4` | `byte[0] & 0x7F`: `0`=Hybrid, `1`=Discrete, `2`=Optimus, `3`=UMA (bit 7 = no-reboot flag) |
| AC Adapter Wattage | `0x00001` | `0x0F` (15) | `0` | `hpqBIOSInt4` | `out[3] * 5` Watts (when `!= 0xFF`) |
| USB-C Scenario | `0x2000B` | `0x01` (1) | `4` | `hpqBIOSInt128` | `out[0]` USB-C adapter status enum |

---

## Building

Requires Visual Studio 2022 Build Tools (MSVC x64 + Windows 10/11 SDK):

```bat
build.bat
```

Or CMake:

```bat
cmake -B build
cmake --build build --config Release
```

---

## Usage

### GUI (`build\badomen-gui.exe`)

Modern dark-mode **GDI+ 32-bit premultiplied ARGB** native UI with Windows 11 semi-transparent **Acrylic frosted glass** backdrop (with automatic alpha fallback and zero Direct3D/DXGI/WARP overhead), 7 sidebar pages (**Dashboard**, **Performance**, **Lighting**, **Automation**, **Device**, **GPU MUX**, **Settings**), live radial arc gauges, an interactive 5-point custom fan curve editor, an interactive glowing laptop keyboard visualizer, full CPU/GPU/RAM/Storage/OS hardware spec sheet, a click-through always-on-top **Floating Vitals HUD**, a floating semi-transparent **Fn+P** Quick Performance Switcher overlay (**Eco**, **Balanced**, **Performance**, **Unleashed**), and a custom OMEN-diamond system tray icon.

**Custom Fan Curve, Smart Automation & Floating Vitals HUD**:
- **Custom 5-Point Fan Curve** (`Performance` tab): Drag 5 `(°C -> %)` control points directly on the curve graph or load `Quiet` / `Balanced` / `Aggressive` presets. Tracks the hottest live reading across CPU (ACPI thermal zone), NVIDIA GPU (NVML), and BIOS IR/VRM/PCH sensors (displaying the active source and warning clearly on GPU/chassis-only devices without an ACPI CPU sensor). Uses 2 °C cool-down hysteresis + smooth ramp-down damping driving BIOS `0x20008 / 0x2E` (with 25s watchdog keepalive and automatic BIOS Auto restore on exit), plus hard thermal safety floors (`>= 86 °C` minimum `75%`, `>= 92 °C` forced `100%`).
- **Battery / AC & Game Auto-Boost** (`Automation` tab): Instant AC/Battery detection (`WM_POWERBROADCAST`) for **Auto-Hz** (e.g., `60 Hz` on battery, `240 Hz` on AC) and **Auto-Eco on Battery** (restoring previous AC profile when plugged in). **Game Auto-Boost** scans watched `.exe` names every 4s on AC using `CreateToolhelp32Snapshot` (zero input hooks, zero DLL injection, anti-cheat safe) to switch into `Performance` or `Unleashed` and restore cleanly on exit.
- **Floating Always-on-Top Vitals HUD** (`Automation` tab, `Dashboard` header, or Tray menu): Click-through (`WS_EX_TRANSPARENT | WS_EX_NOACTIVATE`) per-pixel alpha glass pill (`UpdateLayeredWindow`) displaying live CPU % & °C, GPU °C/W, RAM %, Fan RPM, and active profile badge across 4 screen corners with zero focus steal and 0 MB backing surface when hidden.
- **BIOS CPU Power Sliders & CleanCreek** (`Performance` -> `Power & CleanCreek` sub-tab): Direct BIOS WMI sliders for `PL1`, `PL2`, `PL4` (auto-selecting 1-byte `0x29` or 2-byte `0x37` per `SystemDesignData[4] & 0x10`) and `IccMax`, plus 15-second CleanCreek reverse-fan dust cleaning with live AC and thermal (`CPU < 75 °C`, `GPU < 65 °C`, `IR < 55 °C`) safety checks, Windows shutdown (`WM_ENDSESSION`) stop handling, and persistent startup crash recovery if a cycle is interrupted.
- **External Monitor DDC/CI** (`Displays` -> `External Monitors` sub-tab): Dynamically loads `dxva2.dll` on demand to control brightness, contrast, color presets (`sRGB`, `Warm`, `Neutral`, `Cool`, `User`), and input source (`DP 1/2`, `HDMI 1/2`, `USB-C`) on connected external displays without Admin.

**Settings & Reversible Official OMEN Hub Control**:
- **Settings tab**: Configure **Launch on Windows boot (Elevated)**, **Close button minimizes to system tray**, **Start minimized to tray**, **Semi-transparent Acrylic UI & Fn+P overlay**, and **Disable Official OMEN Gaming Hub Background**.
- **Cleanly Reversible Official Hub Disable**: Stops `OmenCommandCenterBackground.exe` & helper processes, disables `HPOmenCap` service, disables OMEN scheduled tasks (`OmenInstallMonitor*`, `OmenOverlay*`, `KeyboardRemap*`), and sets UWP `OmenBackground` startup to disabled so the physical **OMEN Key** and **Fn+P** trigger only BadOmen. Saves the exact original service start type, task list, and UWP startup state in `%APPDATA%\BadOmen\config.ini` so toggling off (or running `badomen hub enable`) cleanly restores everything without deleting any files.

**Resident Background & Tray Service**:
- **Close (`X`) hides to system tray** instead of killing the app, keeping `Thermal Vitals`, keyboard animations, manual fan watchdog keepalive, and the physical **OMEN Key** / **Fn+P** listener running continuously at **~0.5–1.5 MB** working set.
- **Single-instance guard**: launching `badomen-gui.exe` again (or pressing the OMEN Key / clicking the tray icon) restores the running window.
- **Right-click Tray Menu**: instant switching of Performance Profiles, Fan Modes (`BIOS Auto` / `Max Fan`), all 9 Lighting modes + Backlight toggle, Display Refresh Rates, **Start with Windows (Elevated)**, and **Quit BadOmen**.
- **Silent Elevated Startup (`--tray`)**: toggle **Start with Windows (Elevated)** in `GPU & System` or the tray menu to register a zero-UAC Task Scheduler logon task (`BadOmenTray`) launching `badomen-gui.exe --tray`.
- **Persistent Settings**: saves and auto-restores your lighting effect, speed, direction, zone colors, brightness, thermal profile, and Windows Power Mode sync in `%APPDATA%\BadOmen\config.ini`.

**Keyboard Lighting Animations** (works on 4-Zone WMI, 1-Zone Victus WMI, and USB HID LampArray keyboards, with live interactive keycap preview):
- `Rainbow Wave` - smooth HSV rainbow flowing across physical `Left -> WASD -> Center -> Right` coordinates
- `Breathing` - perceptual gamma-eased pulse of your current zone palette
- `Color Cycle` - synchronized full-spectrum morph
- `Scanner` - Larson/Knight-Rider glowing beam sweeping back and forth (uses WASD color, defaults to OMEN Red)
- `Fire` - organic flickering ember palette across zones
- `Cyber Wave` - neon Cyan / Violet / Magenta / Gold gradient wave
- `Starlight` - twinkling starfield over deep indigo
- `Thermal Vitals` - live temperature-reactive lighting (tracks hottest CPU ACPI / NVIDIA NVML / BIOS sensor: Blue `<45 C` -> Cyan -> Green -> Amber -> pulsing OMEN Red `>=88 C`)

### CLI (`build\badomen.exe`)

```powershell
# Works without Admin
.\build\badomen.exe info
.\build\badomen.exe sensors
.\build\badomen.exe display get
.\build\badomen.exe display set 60
.\build\badomen.exe monitor list
.\build\badomen.exe monitor brightness 0 75
.\build\badomen.exe monitor input 0 dp1
.\build\badomen.exe power get
.\build\badomen.exe power set efficiency
.\build\badomen.exe hid list
.\build\badomen.exe hid set #00DCFF

# BIOS WMI commands (run from elevated PowerShell / Terminal)
.\build\badomen.exe probe
.\build\badomen.exe status
.\build\badomen.exe perf set unleashed
.\build\badomen.exe perf set performance
.\build\badomen.exe perf set eco
.\build\badomen.exe fan get
.\build\badomen.exe fan max on
.\build\badomen.exe fan set 65 --keepalive
.\build\badomen.exe fan auto
.\build\badomen.exe powerlimit set 65 95 140 140
.\build\badomen.exe powerlimit reset
.\build\badomen.exe cleancreek status
.\build\badomen.exe cleancreek start
.\build\badomen.exe cleancreek stop --profile performance
.\build\badomen.exe gpupower get
.\build\badomen.exe gpupower set max
.\build\badomen.exe gpu get
.\build\badomen.exe gpu set discrete
.\build\badomen.exe rgb get
.\build\badomen.exe rgb preset cyber
.\build\badomen.exe rgb zone wasd #00FFAA
.\build\badomen.exe rgb idle on
.\build\badomen.exe rgb anim wave --speed 60
.\build\badomen.exe rgb anim scanner --color #FF0020
.\build\badomen.exe rgb anim fire
.\build\badomen.exe rgb anim thermal
.\build\badomen.exe hub status
.\build\badomen.exe hub disable
.\build\badomen.exe hub enable
.\build\badomen.exe watch --launch-gui
```

---

## Author & Support

Made by [fl0w](https://codefl0w.xyz) ([GitHub](https://github.com/codefl0w) | [X / Twitter](https://x.com/codefl0w_) | [Telegram](https://t.me/codefl0w) | [Buy Me a Coffee](https://buymeacoffee.com/fl0w)).
