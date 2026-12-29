<div align="center">

<img src="assets/logo.svg" alt="BadOmen logo" width="160" height="160">

# BadOmen

**The lightweight, near-full replacement for HP OMEN Gaming Hub - ~100x less RAM, instant launch, zero ads, and features the official app doesn't even have.**

<p>
  <img alt="Windows 10 / 11" src="https://img.shields.io/badge/Windows-10%20%2F%2011%20x64-E61020?style=flat-square&labelColor=0f1620&logo=windows&logoColor=white">
  <img alt="HP OMEN & Victus" src="https://img.shields.io/badge/laptops-HP%20OMEN%20%26%20Victus-E61020?style=flat-square&labelColor=0f1620">
  <img alt="RAM Footprint" src="https://img.shields.io/badge/RAM-~6%20MB%20open%20%7C%20%3C1%20MB%20tray-E61020?style=flat-square&labelColor=0f1620">
  <img alt="Zero Bloat" src="https://img.shields.io/badge/size-765%20KB%20single%20EXE-E61020?style=flat-square&labelColor=0f1620">
  <a href="https://github.com/codefl0w/BadOmen/actions/workflows/ci.yml"><img alt="CI" src="https://img.shields.io/github/actions/workflow/status/codefl0w/BadOmen/ci.yml?branch=main&style=flat-square&label=CI&labelColor=0f1620"></a>
  <a href="LICENSE"><img alt="License" src="https://img.shields.io/github/license/codefl0w/BadOmen?style=flat-square&labelColor=0f1620&color=E61020"></a>
  <a href="https://github.com/codefl0w/BadOmen/stargazers"><img alt="GitHub stars" src="https://img.shields.io/github/stars/codefl0w/BadOmen?style=flat-square&labelColor=0f1620&color=E61020"></a>
  <a href="https://github.com/codefl0w/BadOmen/releases"><img alt="Latest Release" src="https://img.shields.io/github/v/tag/codefl0w/BadOmen?style=flat-square&include_prereleases&label=version&labelColor=0f1620&color=E61020"></a>
</p>

<p>
  <a href="#why-ditch-omen-gaming-hub">Why BadOmen</a> &nbsp;&middot;&nbsp;
  <a href="#showcase">Showcase</a> &nbsp;&middot;&nbsp;
  <a href="#what-you-get">Features</a> &nbsp;&middot;&nbsp;
  <a href="#get-started">Download</a> &nbsp;&middot;&nbsp;
  <a href="#cli-power-tools">CLI</a> &nbsp;&middot;&nbsp;
  <a href="#for-developers--tinkerers">Protocol Docs</a>
</p>

</div>

---

Love your **HP OMEN** or **HP Victus** laptop, hate waiting 10 seconds for an ad-filled browser app to eat **700+ MB of RAM** just so you can change your fan speed or keyboard color?

**BadOmen** replaces HP OMEN Gaming Hub with a razor-sharp, native Windows app that opens **instantaneously**, uses **~6 MB of RAM** when open (and **under 1 MB** in your system tray), fits in a single **765 KB** executable, and unlocks live keyboard animations, smart battery/game automation, and custom fan curves that don't need Light Studio, background updaters, or an HP account.

No ads. No popups. No storefronts. No login walls. No telemetry. No sketchy kernel drivers. Just your laptop hardware, under your control.

### At a glance

| | Official OMEN Gaming Hub | BadOmen |
|---|---|---|
| **RAM usage (Task Manager)** | `700+ MB` idle + background services | **`~6 MB`** open, **`< 1 MB`** in tray (**~100x lighter**) |
| **Launch speed** | 5-15s splash screen & web app boot | **Instantaneous** (click or press the OMEN Key and it's there) |
| **App size & setup** | Hundreds of MB + Store app + background services | **Single ~765 KB portable EXE** (zero dependencies, zero installer) |
| **Keyboard RGB effects** | Static colors unless you install bloated Light Studio | **8 live animations built in** (including live temp-reactive *Thermal Vitals*) |
| **Ads, accounts & bloat** | Game store ads, giveaways, sign-in prompts, telemetry | **Zero ads, zero login, zero network calls** |
| **Anti-cheat friendly** | Extra vendor drivers & heavy game overlays | **Zero custom kernel drivers**, zero input hooks, zero DLL injection |

---

## Why Ditch OMEN Gaming Hub?

- **Instantaneous App Open & OMEN Key Toggle:** Stop waiting for a web browser to cold-boot every time you hit the **OMEN Key**. BadOmen wakes from the system tray in a blink, and pressing the OMEN Key again hides it right back into the background.
- **~100x Less RAM, Zero Background Drag:** Native Win32 + frosted Windows 11 Acrylic glass with ~9 total threads and zero browser engine. Keep your RAM and CPU cycles for actual games instead of an idle control panel.
- **Keyboard Animations the Official App Doesn't Even Give You:** Turn any 4-zone OMEN, 1-zone Victus, or USB HID RGB keyboard into a live lightshow without touching Light Studio: watch your keys shift color live with your actual CPU/GPU temperature (*Thermal Vitals*), sweep a Knight Rider *Scanner* beam, flicker like *Fire*, or flow through *Rainbow Wave*, *Cyber Wave*, *Starlight*, *Breathing*, and *Color Cycle*.
- **One-Click Official Hub Mute (100% Reversible):** Want your **OMEN Key** and **Fn+P** shortcut to trigger only BadOmen without uninstalling HP's software? Flip one switch in Settings to cleanly pause OMEN Gaming Hub's background tasks and services. Flip it back anytime to restore everything exactly as it was.
- **Built for Every OMEN & Victus:** Instead of being hardcoded for one laptop, BadOmen auto-detects your model's fans, RPM limits, thermal modes (including legacy 2018-2020 and modern 2021-2026+ laptops), GPU MUX options, and keyboard layout the moment it opens.

---

## Showcase

<table>
  <tr>
    <td width="50%" align="center">
      <img src="assets/dashboard.png" alt="BadOmen Dashboard" width="100%">
      <br><sub><b>Dashboard</b> - Live CPU temp &amp; load, GPU watts &amp; temp, RAM, one-click refresh rate &amp; lighting (<code>RAM 6.0 MB</code>)</sub>
    </td>
    <td width="50%" align="center">
      <img src="assets/performance.png" alt="BadOmen Performance and Custom Fan Curve" width="100%">
      <br><sub><b>Performance &amp; Custom Fan Curve</b> - Drag 5 curve points with live CPU/GPU/chassis temp tracking &amp; safety floors</sub>
    </td>
  </tr>
  <tr>
    <td width="50%" align="center">
      <img src="assets/lighting.png" alt="BadOmen Keyboard Lighting" width="100%">
      <br><sub><b>Keyboard Lighting</b> - Glowing live keyboard preview, 8 animated effects, presets, brightness &amp; idle timeout</sub>
    </td>
    <td width="50%" align="center">
      <img src="assets/power-cleancreek.png" alt="BadOmen CPU Power Sliders and CleanCreek" width="100%">
      <br><sub><b>CPU Power Sliders &amp; CleanCreek</b> - Direct PL1/PL2/PL4/IccMax power tuning &amp; reverse-fan dust cleaning</sub>
    </td>
  </tr>
</table>

<div align="center">
  <img src="assets/osd.png" alt="Fn+P Quick Performance Switcher Overlay" width="540">
  <br><sub><b>Fn+P Quick Performance Switcher</b> - Sleek frosted glass overlay cycling Eco, Balanced, Performance &amp; Unleashed</sub>
  <br><br>
  <img src="assets/hud.png" alt="Floating Always-on-Top Vitals HUD" width="440">
  <br><sub><b>Floating Vitals HUD</b> - Click-through always-on-top glass pill showing live CPU, GPU, RAM, Fan RPM &amp; active mode</sub>
</div>

---

## What You Get

### Performance, Cooling & Power Tuning
- **Fn+P Quick Switcher Overlay:** Cycle through **Eco**, **Balanced**, **Performance**, and **Unleashed** right from your keyboard with a semi-transparent frosted overlay and automatic Windows Power Mode sync.
- **Interactive 5-Point Custom Fan Curve:** Drag points right on the live graph or load **Quiet**, **Balanced**, or **Aggressive** presets. Tracks the hottest sensor across your **CPU**, **GPU**, and **chassis** with smooth anti-hunting damping and built-in emergency safety floors (`>= 86 C` min `75%`, `>= 92 C` full `100%`) so your laptop stays cool even under heavy CPU-only loads.
- **Direct CPU Power Sliders:** Tune sustained (`PL1`), burst (`PL2`), peak (`PL4`), and core current (`IccMax`) limits straight in hardware with automatic power-brick safety caps and one-click stock reset.
- **CleanCreek Reverse-Fan Dust Cleaning:** Trigger a 15-second reverse-fan dust purge on supported laptops, guarded by live AC power and CPU/GPU/chassis thermal checks plus automatic recovery if interrupted.
- **GPU MUX & GPU Power Budget:** Switch between **Hybrid**, **Discrete**, **Optimus**, and **UMA** graphics modes, and toggle Custom TGP (`cTGP`) and NVIDIA Dynamic Boost (`PPAB`).

### Next-Level Keyboard Lighting (No Light Studio Needed)
- **8 Smooth Live Animations:** *Rainbow Wave*, *Breathing*, *Color Cycle*, *Scanner*, *Fire*, *Cyber Wave*, *Starlight*, and *Thermal Vitals* (live heat-map lighting that glows cool blue at idle and pulses OMEN red when running hot) with adjustable speed, direction, and live interactive keycap preview.
- **Broad Keyboard Support:** Works with 4-zone OMEN RGB keyboards, 1-zone Victus RGB keyboards, legacy 2018-2020 OMEN keyboards, and USB HID RGB keyboards.
- **Complete Backlight Control:** Instant brightness slider, quick presets (*OMEN*, *Red*, *Cyber*, *Vapor*, *White*), `Fn+F4` sync, and BIOS backlight idle auto-off toggle.

### Set-and-Forget Automation & Everyday Quality of Life
- **Battery & AC Auto-Switching:** Automatically drop to `60 Hz` and **Eco** mode the instant you unplug, then snap right back to `240 Hz` and your preferred profile when you plug back in.
- **Anti-Cheat-Safe Game Auto-Boost:** Add your favorite games and BadOmen automatically shifts into **Performance** or **Unleashed** when they launch and returns to normal when you quit - zero hooks, zero overlays injected into games.
- **Floating Always-on-Top Vitals HUD:** Pin a featherweight, click-through glass pill to any corner of your screen for live CPU %/temp, GPU temp/watts, RAM %, Fan RPM, and active mode without stealing focus.
- **External Monitor Control (DDC/CI):** Adjust brightness, contrast, color presets, and HDMI/DisplayPort/USB-C inputs on connected external monitors directly inside BadOmen without touching clunky monitor buttons.
- **Full System Specs & Silent Boot:** Inspect CPU, GPU, RAM sticks, SSDs, and BIOS info in one tab. Close to tray to stay under `1 MB` RAM, and enable **Launch on Windows boot (Elevated)** in Settings for silent, zero-UAC startup.

---

## Get Started

### 1. Download a Prebuilt Release (Fastest)

Grab the latest build from **[GitHub Releases](https://github.com/codefl0w/BadOmen/releases)**:

- **`BadOmen_<version>_Windows_x64.zip`** - Portable bundle with both GUI and CLI
- **`badomen-gui_<version>_Windows_x64.exe`** - Just the GUI + tray app (single file!)
- **`badomen_<version>_Windows_x64.exe`** - Just the CLI tool
- **`SHA256SUMS.txt`** - Checksums to verify your download

No installer. No runtime pack. Drop it anywhere and run it.

### 2. Recommended First-Run Setup (30 Seconds)

1. Launch `badomen-gui.exe` (click **Elevate (Admin)** in the bottom-left if you want full BIOS control over fans, thermal profiles, GPU MUX, and WMI keyboard lighting).
2. Open **Settings** and toggle **Disable Official OMEN Gaming Hub** so your **OMEN Key** and **Fn+P** stop launching HP's app (100% reversible in one click).
3. Turn on **Launch on Windows boot (Elevated)** and **Start minimized to tray** - BadOmen will silently take over at login with zero UAC popups and `< 1 MB` RAM.

> **Using without Administrator?** Telemetry (CPU % & temperature, NVIDIA GPU stats, RAM, battery), display refresh rate switching, external monitor DDC/CI, Windows Power Mode, USB HID RGB, and the Floating Vitals HUD all work as a standard user. Only HP's BIOS controls require elevation due to Windows' WMI security policy.

---

## CLI Power Tools

Prefer scripting, Stream Deck triggers, or terminal shortcuts? `badomen.exe` puts every single hardware switch in a tiny standalone CLI.

<details>
<summary><b>Click to expand CLI command cheat sheet</b></summary>

```powershell
# Works without Administrator
badomen info                                  # System specs, display, power, CPU/GPU telemetry & HID
badomen sensors                               # Live CPU %/temp, RAM, GPU & BIOS sensors
badomen display get                           # Current resolution and supported refresh rates
badomen display set 60                        # Switch primary display refresh rate
badomen monitor list                          # List connected external DDC/CI monitors
badomen monitor brightness 0 75               # Set external monitor #0 brightness to 75%
badomen monitor input 0 dp1                   # Switch monitor input (dp1|dp2|hdmi1|hdmi2|usbc)
badomen monitor preset 0 srgb                 # Color preset (srgb|warm|neutral|cool|user)
badomen power get                             # Read Windows Power Mode
badomen power set efficiency                  # Set efficiency | balanced | performance
badomen hid list                              # List USB HID RGB devices
badomen hid set #00DCFF                       # Set USB HID RGB color

# BIOS hardware controls (run from an Administrator terminal)
badomen probe                                 # Probe your laptop's OMEN/Victus capabilities
badomen status                                # Full live hardware & BIOS status
badomen perf set unleashed                    # eco | cool | quiet | balanced | performance | unleashed
badomen fan get                               # Live fan RPMs, Max Fan & factory RPM table
badomen fan max on                            # Toggle Max Fan (on | off)
badomen fan set 65 --keepalive                # Set fan speed % (with keepalive)
badomen fan auto                              # Return fans to BIOS Auto
badomen powerlimit set 65 95 140 140          # Set CPU PL1, PL2, PL4 (W) & IccMax (A)
badomen powerlimit reset                      # Reload stock BIOS power limits
badomen cleancreek status                     # Check CleanCreek reverse-fan support
badomen cleancreek start                      # Run 15s reverse-fan dust purge
badomen cleancreek stop --profile performance # Stop CleanCreek and restore chosen profile
badomen gpu get                               # Read current & supported GPU MUX modes
badomen gpu set discrete                      # hybrid | discrete | uma | optimus
badomen gpupower get                          # Read cTGP, Dynamic Boost & D-state
badomen gpupower set max                      # min | med | max
badomen rgb get                               # Read keyboard RGB colors & backlight state
badomen rgb preset cyber                      # omen | red | cyan | white | cyber | vapor | matrix | off
badomen rgb zone wasd #00FFAA                 # Set a single zone (right|center|left|wasd)
badomen rgb idle on                           # Toggle keyboard backlight idle auto-off
badomen rgb anim thermal                      # wave | breathe | cycle | scanner | fire | cyber | starlight | thermal
badomen hub status                            # Check official OMEN Hub background state
badomen hub disable                           # Cleanly pause official Hub (reversible)
badomen hub enable                            # Restore official Hub
badomen watch --launch-gui                    # Listen for OMEN Key, Fn+P & Fn+F4 events
```

</details>

---

## For Developers & Tinkerers

### Complete Reverse-Engineered HP OMEN & Victus Protocol Docs

Want to build your own tool in Rust, Python, C#, or Go, or port BadOmen's controls to Linux? Every single BIOS WMI command, byte offset, bitfield, USB HID LampArray report, hotkey event ID, and driverless OS API reverse-engineered from OMEN Gaming Hub (`1101.2612.3.0`) is documented in standalone detail in [`docs/`](docs/README.md):

- **[Overview & Architecture](docs/README.md)** - Official Hub stack vs direct hardware access & privilege matrix
- **[BIOS WMI Transport](docs/wmi-transport.md)** - `root\wmi` (`hpqBIntM`), `"SECU"` packet format, buckets & return codes
- **[All 35+ BIOS Commands](docs/bios-commands.md)** - Profiles, fan tables, CleanCreek, power sliders, GPU MUX, sensors & extra IL findings
- **[Keyboard & HID Lighting](docs/lighting.md)** - 4-Zone/1-Zone WMI buffers, brightness, idle timeout & USB HID LampArray
- **[Hotkeys & Hub Control](docs/events-and-hub.md)** - OMEN Key / `Fn+P` / `Fn+F4` events & reversible Hub disable internals
- **[Driverless OS & Monitor APIs](docs/system-apis.md)** - ACPI CPU temp, NVML, Windows Power Mode, DDC/CI & fan curve safety logic

### Building from Source

Requires **Visual Studio 2022 Build Tools** (MSVC x64 C++20 + Windows 10/11 SDK):

```bat
git clone https://github.com/codefl0w/BadOmen.git
cd BadOmen
build.bat
```

Or with CMake:

```bat
cmake -B build -A x64
cmake --build build --config Release
```

Run the protocol & safety unit tests:

```powershell
.\build\badomen_tests.exe
```

---

## License

Licensed under the terms in [LICENSE](LICENSE).

---

## Author & Support

Made by **[fl0w](https://codefl0w.xyz)** ([GitHub](https://github.com/codefl0w) &middot; [X / Twitter](https://x.com/codefl0w_) &middot; [Telegram](https://t.me/codefl0w) &middot; [Proton Mail](mailto:fl0w_dev@protonmail.com)).

If BadOmen freed up 700 MB of your RAM and rescued your sanity, consider buying me a coffee:

<a href="https://buymeacoffee.com/fl0w" target="_blank" rel="noopener noreferrer">
  <img width="260" alt="Buy Me a Coffee" src="https://github.com/user-attachments/assets/2e6d44c8-9640-4cb3-bcc8-989595d6b7e9"/>
</a>
