# BIOS Hardware Events (`hpqBEvnt`) & Official OMEN Hub Control

HP OMEN and Victus laptops deliver dedicated hardware hotkey presses (the OMEN diamond key, `Fn+P`, and `Fn+F4`) as ACPI-WMI event notifications rather than standard Win32 keyboard scan codes.

Reference implementation: [src/wmi_bios.cpp](../src/wmi_bios.cpp), [src/hub_control.h](../src/hub_control.h), [src/hub_control.cpp](../src/hub_control.cpp), [src/config.cpp](../src/config.cpp).

---

## 1. Subscribing to `hpqBEvnt` Events

- **Namespace**: `ROOT\WMI`
- **Event Class**: `hpqBEvnt`
- **WQL Query**: `SELECT * FROM hpqBEvnt`
- **COM Method**: `IWbemServices::ExecNotificationQuery(L"WQL", L"SELECT * FROM hpqBEvnt", WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &event_enum)`
- **Privilege**: Administrator required (same `root\wmi` ACL as `hpqBIntM`).

### Architecture Tip: Dedicated Blocking Thread

Run `event_enum->Next(timeout_ms, 1, &obj, &returned)` on a **separate** `HpWmiBios` connection and thread from your command worker:

- Use a blocking timeout such as `500 ms` so the thread sleeps at `0%` CPU while staying responsive to shutdown signals.
- Never share a single `IWbemServices*` across two threads without marshaling (`COINIT_MULTITHREADED` with one dedicated connection per worker thread avoids all COM apartment contention).

### Event Payload Properties

Each returned `hpqBEvnt` instance exposes two `uint32` properties: `EventID` and `EventData`.

| Physical Hotkey | `EventID` | `EventData` | Notes |
| --- | --- | --- | --- |
| **OMEN Key** | `29` (`0x1D`) | `8613` (`0x21A5`) | Verified in `HP.Omen.Background.OmenKey.dll` (`Entry.WmiEvent`) and on live hardware. Official Hub responds by launching the `omencommandcenter:` URI. |
| **Fn + P** (Performance Switcher) | `27` (`0x1B`) | `7` (`0x07`) | Triggers the quick thermal profile overlay (`Eco` / `Balanced` / `Performance` / `Unleashed`). |
| **Fn + F4** (Keyboard Backlight) | `13` (`0x0D`) | `0` = OFF, `1` = ON | Fires when firmware toggles keyboard backlight; refresh your cached backlight UI state on receipt. |

---

## 2. How Official OMEN Gaming Hub Interferes With Hotkeys

If HP OMEN Gaming Hub is installed and running in the background, pressing the **OMEN Key** or **Fn+P** wakes HP's listeners (`OmenCommandCenterBackground.exe`, `HPOmenCap`, and scheduled overlay tasks), launching the official Hub or overlay simultaneously with your app.

### Official OMEN Gaming Hub Background Components

1. **UWP Package Family Name**:
   ```text
   AD2F1837.OMENCommandCenter_v10z8vjag6ke6
   ```
2. **Windows Service**:
   - Service name: `HPOmenCap` (HP OMEN System / HSA Capability service, normally `SERVICE_AUTO_START`).
3. **Scheduled Tasks** (matched by prefix, ignoring leading `\`):
   - `OmenInstallMonitor*`
   - `OmenOverlay*`
   - `KeyboardRemap*`
4. **UWP Background StartupTask Registry Key** (`HKCU`):
   ```text
   HKCU\Software\Classes\Local Settings\Software\Microsoft\Windows\CurrentVersion\AppModel\SystemAppData\AD2F1837.OMENCommandCenter_v10z8vjag6ke6\OmenBackground
   Value: State (REG_DWORD)
   ```
   Setting `State = 1` (`DisabledByUser`) prevents Windows from auto-launching the UWP background task at logon without uninstalling the Store package.
5. **Background Processes**:
   - `OmenCommandCenterBackground.exe`
   - `OmenBGMonitor.exe`
   - `OmenInstallMonitor.exe`
   - `OverlayHelper.exe`
   - `OMENOverlay.exe`
   - `OMENOverlayLauncher.exe`
   - `OMENKeyboardRemapLauncher.exe`
   - `OMENKeyboardRemapper.exe`
   - `OmenCommandCenter.exe`

---

## 3. Cleanly Reversible Disable & Restore Procedure

Both disabling and restoring require Administrator privileges and modify **zero** installed HP files.

### Disabling Official Hub (With Backup)

1. Query `schtasks.exe /Query /FO CSV /NH` and find all tasks matching `OmenInstallMonitor*`, `OmenOverlay*`, or `KeyboardRemap*`.
   - **Localization note**: Do not check only for the English string `"Disabled"`; match localized task status strings too (e.g., Turkish `"Devre"`, German `"Deaktiv"`, Spanish `"Deshabil"`).
   - For each currently enabled task, run `schtasks.exe /Change /TN "<name>" /DISABLE` and save the list of task names you disabled.
2. Open service `HPOmenCap` via `OpenSCManagerW` / `OpenServiceW`:
   - Query its original `dwStartType` via `QueryServiceConfigW` and save it (if not already `SERVICE_DISABLED`).
   - Call `ChangeServiceConfigW(..., SERVICE_DISABLED, ...)` and `ControlService(svc, SERVICE_CONTROL_STOP, ...)`. Wait up to ~3 seconds for `SERVICE_STOPPED`.
3. Read `HKCU\...\OmenBackground\State`, back up the original DWORD value once, and write `State = 1`.
4. Enumerate processes with `CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)` and terminate any matching the 9 OMEN Hub executable names above.

### Restoring Official Hub

1. Read the backed-up `HPOmenCap` start type (default `SERVICE_AUTO_START`), restore it with `ChangeServiceConfigW`, and call `StartServiceW`.
2. Re-enable every backed-up scheduled task with `schtasks.exe /Change /TN "<name>" /ENABLE`, and immediately run non-`CustomEvent` logon helper tasks with `schtasks.exe /Run /TN "<name>"`.
3. Restore the backed-up `HKCU\...\OmenBackground\State` DWORD value.

---

## 4. Zero-UAC Elevated Logon Autostart (Task Scheduler)

Because `root\wmi` requires Administrator rights, standard `HKCU\...\Run` autostart entries either launch non-elevated or trigger a UAC prompt at every login. To start silently as Administrator at user logon:

```bat
schtasks.exe /Create /TN "BadOmenTray" /TR "\"C:\path\to\badomen-gui.exe\" --tray" /SC ONLOGON /RL HIGHEST /F
```

To remove it:

```bat
schtasks.exe /Delete /TN "BadOmenTray" /F
```

Check whether it is installed by querying `schtasks.exe /Query /TN "BadOmenTray"` (run this off the UI thread so spawning `schtasks.exe` never stalls GUI startup).
