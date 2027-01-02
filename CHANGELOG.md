# Changelog
The changelog only includes what's new. To read feature descriptions, see [Features](https://github.com/codefl0w/BadOmen?tab=readme-ov-file#what-you-get).


# [0.3.0] - 02.01.2027

### Added

- System Optimizer: Add a fast, lightweight **Optimizer** tab for cleaning Windows temp files, update/crash logs, HP/OMEN junk, safe browser caches (never touching logins, passwords, or cookies), game launcher caches, opt-in GPU shader caches, and the Recycle Bin, alongside an instant **Boost RAM** button that clears standby memory and trims idle apps without freezing your PC
- Multi-Profile Fan Curves: Add 4 customizable fan curve profile slots (`Quiet`, `Balanced`, `Gaming`, `Custom`) that save independently and can be switched from the Performance tab, the system tray menu, or the CLI
- Fan Curve Import & Export: Export single fan curve profiles or all 4 profiles as clean shareable JSON files, and import curves back in with automatic thermal safety checks

### Improved

- Official Hub Disabler: Now also stops and disables HP Insights Analytics, HP companion background services, and hidden OMEN background tasks so they stop restarting at boot and overriding your settings, with automatic boot enforcement when enabled (still cleanly reversible anytime)
- Keyboard Lighting on Boot: When launch-on-boot is enabled, BadOmen now automatically restores your last saved keyboard colors, brightness, backlight state, idle auto-off, and lighting animation right after startup
- Tray Memory & Idle Efficiency: Release graphics and NVIDIA driver resources while hidden in the tray, slow background polling when idle, and manage Windows scheduled tasks directly instead of spawning background helper commands for lower tray RAM, faster startup, and reliable non-English Windows support
- Laptop Autostart Reliability: Launch-on-boot now starts properly on battery power and stays running without being stopped when unplugging your charger or after 72 hours of uptime
- Codebase: Split the desktop GUI into smaller, focused modules for faster builds and easier maintenance because it was a 6K LoC mess

### Fixed

- Cooling & Thermal Safety: Added fail-safe fan speed floors when temperature sensors are unavailable, faster wake-up from silent idle under sudden CPU load, desktop fan curve support, and proper chassis sensor fallback on newer 2026+ laptops
- Hybrid GPU & Power Recovery: Prevented sleeping NVIDIA GPUs from being woken up unnecessarily or leaving stale gaming heat and power limits active after going to sleep, and ensured GPU power limits recover cleanly after switching chargers or waking from sleep
- Hotkeys, Lighting & Settings Stability: Fixed a rare background loop that could cause high CPU usage and stop OMEN/Fn+P hotkeys after sleep, paused keyboard animations whenever the backlight is off, prevented settings saves from overwriting Eco 60 FPS cap recovery or Hub backups, and restored your previous profile when unplugging AC during Game Auto-Boost


# [0.2.0] - 31.12.2026

### Added

- Performance Profiles: Eco, Balanced, Performance, and Unleashed now apply full CPU and GPU power budgets instead of just changing the thermal label, so switching modes actually changes speed, heat, and fan behavior
- Adaptive Power Governor: Automatically balances CPU and GPU power on AC to keep chassis temperatures under your limit, prevent battery drain during heavy gaming, and protect against overheating or under-wattage chargers (with Unleashed Surface Limit and Max Battery Drain sliders in the BIOS Power tab)
- GPU Tuning & Eco 60 FPS Cap: Add opt-in NVIDIA GPU Core and Memory clock offset controls (plus a one-click `+150/+200 MHz` boost preset and instant Reset) and an Eco 60 FPS Cap toggle that caps global frame rate in Eco mode and restores your previous setting when leaving Eco
- Desktop & Enthusiast Hardware Support: Add CPU Load-Line Calibration controls on supported boards, Memory XMP certification and speed info in the Device tab, and 7-fan per-slot speed control for OMEN desktops
- Smart Fan Engine: Auto mode now tracks CPU, GPU, and chassis surface temperatures together with smooth ramp-up, zero-RPM idle in Balanced mode, and proper mode ceilings so Balanced stays quiet while Unleashed ramps up fast

### Improved

- Battery & Idle Efficiency: Sleeping NVIDIA GPUs on Hybrid laptops are no longer woken up by background monitoring, saving idle power and showing `Sleeping (D3)` instead
- Windows 11 Power Sync: Performance profiles now sync properly with Windows 11's separate AC and Battery power modes instead of resetting on plug/unplug
- Fan Control: Custom fan curves react more smoothly without constant speed hunting, speed up when the laptop surface gets warm, and show live target RPM and active sensor on the Dashboard and Performance tabs
- BIOS Power Tab: Reorganized into a cleaner layout with a 2x2 CPU power grid, live Adaptive Power Governor status, and CleanCreek below
- Sleep Recovery: Thermal profiles, power limits, GPU power budgets, and fan control now re-apply automatically after waking from sleep
- Documentation: Expanded `docs/` with newly discovered BIOS and GPU tuning protocols

### Fixed

- Fan Control: Fixed BIOS fighting or overriding custom fan curves and manual fan speeds, fixed fans getting stuck after switching profiles, and fixed idle `0 RPM` fans showing blank readings
- Profile Persistence: Keep profiles and fan overrides active while BadOmen sits in the tray so firmware no longer silently resets them
- Performance Profiles: Fixed Eco mode behavior and ensured GPU power limits update cleanly on every profile switch instead of getting stuck on an earlier mode
- CPU Power Limits: Fixed false thermal-throttling readouts and Intel power-limit writes


# [0.1.0] - 29.12.2026

### Added

- Initial release of BadOmen, a lightweight native replacement for HP OMEN Gaming Hub (~6 MB RAM open, under 1 MB in the system tray, zero custom kernel drivers)
- Performance & Cooling: Eco, Balanced, Performance, and Unleashed profiles, Windows Power Mode sync, 5-point Custom Fan Curve editor with safety floors, Max Fan and manual fan controls, BIOS CPU power sliders, and CleanCreek reverse-fan dust cleaning
- Telemetry & Displays: Live CPU/GPU/RAM/fan monitoring, Device hardware specs tab, refresh rate switching, BIOS GPU MUX switcher, GPU power presets, and external monitor brightness/contrast/input controls
- Keyboard Lighting: Automatic 4-Zone, 1-Zone, and USB HID keyboard detection with interactive zone visualizer, brightness and idle auto-off controls, presets, and 8 live lighting animations (including temperature-reactive Thermal Vitals)
- Hotkeys, Automation & Tray: OMEN Key front/tray toggle, semi-transparent `Fn+P` quick profile switcher, `Fn+F4` backlight sync, always-on-top Floating Vitals HUD, automatic battery refresh-rate and Eco switching, Game Auto-Boost, silent logon autostart, and one-click reversible disabling of official OMEN Gaming Hub background services
