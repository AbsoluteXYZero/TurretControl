# Turret Control

A small Windows app for the **Razer Turret for Xbox** (wireless keyboard and mouse). It replaces Razer Synapse for this device. You do not need Synapse or any Razer driver.

It shows both batteries in a widget on the taskbar. It also controls the lighting, the sleep timeouts, DPI, the polling rate and button mapping, and it can turn off the Xbox key.

![The taskbar widget](docs/images/widget-taskbar.png)

## Privacy

Turret Control makes no internet connections at all. It has no tracking, no telemetry, no update check and no accounts. It talks only to the Turret's USB receiver and to Windows on your own PC.

You can check this: the exe links no network library (no `ws2_32`, `winhttp` or `wininet`), and the source has no network code. Only the build downloads its two libraries, SDL and Dear ImGui, from GitHub when you build it yourself.

The diagnostic log is off by default. When you turn it on, it stays on your PC.

## Features


- **Taskbar widget:** the keyboard and the mouse, each with its battery percentage and a bar that drains. The widget sits left of the tray.
  - The number turns orange at 15% and red at 5%. While a device charges, the number and the bar are green (you can turn this off).
  - Settings for size, overall thickness, and the thickness of the number, the glyph and the bar.
  - A left-click opens or hides the settings window. A right-click opens the menu.
  - When the taskbar has no room, the widget gets smaller. If there is still no room, two battery icons show in the tray instead.
- **Low battery:** Windows notifications for both devices. At 5% or less, the mouse blinks red.
- **Synced lighting:** Spectrum cycling, Static, Breathing (one, two or random colors), Reactive, Wave, Starlight or Off. One brightness for both devices. The keyboard and the mouse each keep their own effect timer, so the app syncs them again on a timer that you choose.
- **Xbox key:** turn it off. The Fn media keys keep working, and Fn+F11 and Fn+F12 change the brightness.
- **Mouse:** DPI (100 to 16000) and polling rate (500 or 1000 Hz).
- **Sleep timeouts:** set in minutes, for each device. Synapse limits these to 15 minutes; this app does not.
- **Keep both awake while either is in use** (on by default): the keyboard does not fall asleep while you use only the mouse, and the other way round. Both sleep your own timeout after the last input from either one.
- **Button mapping:** give the four extra mouse buttons and any keyboard key (except Fn and the Xbox key) a new job: a key, a key combination, a mouse button, a media key, or nothing.
- **Start with Windows**, from the settings window.
- **Diagnostic log**, off by default, to help find and fix problems. It never records your keys.

## Screenshots

| Settings | Button mapping open |
|---|---|
| ![The settings window](docs/images/app.png) | ![The settings window with the button mapping panel open](docs/images/app-expanded.png) |

The widget while charging, and its settings:

![The widget while charging](docs/images/widget-states.png)

![The widget settings dialog](docs/images/widget-settings.png)

## Requirements

- Windows 10 or Windows 11, 64-bit.
- The Razer Turret for Xbox USB receiver (USB ID `1532:0904`) plugged into the PC.
- No admin rights, no Synapse and no Razer drivers.

If Synapse runs at the same time, it can change the lighting back. Close Synapse or uninstall it.

## Install

1. Download `TurretControl.exe` from the [latest release](https://github.com/AbsoluteXYZero/TurretControl/releases/latest).
2. Put it in a folder of your choice and run it. Nothing gets installed.
3. Left-click the widget, or the tray icon, to open the settings.

The exe is not signed. The first time you run it, Windows SmartScreen may show "Windows protected your PC". Select **More info**, then **Run anyway**.

The app keeps its settings in `%APPDATA%\TurretControl\settings.json`.

**Diagnostic log:** off by default. Turn it on in the settings window (**General > Diagnostic log**) only to help find a problem. It then writes `log.txt` in the same folder, and the settings window shows that path. **Open log folder** in the right-click menu of the taskbar widget (or of the tray icons) opens the folder. The log holds only the app's own events, such as connections, device wakes, failed commands and settings sent. It never records the keys you type or the mouse movements.

## How it behaves

Some things work differently from Synapse. Most of them come from how the Turret reports its state.

**Timing**
- **Battery levels:** the app reads both batteries once every 60 seconds. A percentage can be up to a minute old.
- **Charging:** the app checks for a charge cable every 10 seconds. The green charging color can take up to 10 seconds to show or go away.
- **Sleep and wake-up:** a device that sleeps shows `--` in the widget. The app notices the sleep within 10 seconds. When you then press a key or move a mouse, the app checks the sleeping device at once (at most every 3 seconds), so a wake shows in about a second. It then sends all settings to that device, and it sends the brightness and the lighting again 5 seconds later. Input from any keyboard or mouse starts this check, because Windows does not say which device the input came from.
- **Low reading after a wake:** right after a long sleep, the mouse can report 0-5% for a few seconds. So for 30 seconds after a wake, the app checks a reading of 5% or less again 3 seconds later, before it warns or blinks. The widget shows the last known level meanwhile.
- **Receiver unplugged:** the widget shows `?`. After you plug the receiver in again, the app can take up to 60 seconds to reconnect. Then it sends all settings again. The tray menu item **Reconnect and apply all settings** does it at once.
- **Taskbar room:** the widget checks the free space on the taskbar every 2 seconds, so it can take a moment to move or shrink after you open a new app.

**Lighting**
- **Effects drift apart:** the keyboard and the mouse each run their own effect timer, so an animated effect slowly gets out of step. The app sends the effect again on the **Sync** timer (every 5 minutes by default) to line them up. **Resync now** does it at once.
- **After a device wakes up:** the device that slept starts its effect on its own, so the two devices are out of step for about a second, until the app sees the wake (see **Sleep and wake-up**). Then the app sends the effect to both devices again, and they are in step. If a device slept less than 10 seconds before it woke, the app may miss the wake; the **Sync** timer or **Resync now** lines them up.
- **Spectrum cycling is drawn by the app:** the app sends about 10 colors per second to both devices, so the colors match. This uses a very small amount of CPU. The keyboard fades between colors, so it can look slightly behind the mouse. A slower **Spectrum speed** makes this harder to see.
- **Mouse brightness:** the mouse sometimes ignores its brightness command, so the app dims the mouse by sending darker colors instead. **Breathing, random colors** cannot be dimmed this way, so on the mouse it always shows at full brightness.
- **Low battery blink:** at 5% or less, if the mouse is not charging, it blinks red. This replaces the lighting effect until you charge the mouse.

**Keep both awake**
- Each device counts its sleep time only from its own key presses or movements, and no command restarts that count. So while there was input in the last sleep timeout, the app gives that device the longest timeout (1092 minutes). After no input for your own timeout, the app sets your timeout back, and the device sleeps at once.
- The app checks this every 5 seconds. Input from any keyboard or mouse counts, because Windows does not say which device it came from.
- When the app exits, and before the PC sleeps, it sets your own timeouts back. If the app is ended abruptly (for example from Task Manager), the devices keep the long timeout until the app runs again.

**Keyboard**
- **Xbox key:** to turn the Xbox key off, the app puts the keyboard in Razer's "driver mode". It checks this mode once a minute and sets it again if something changed it, for example Synapse or a reconnect. So after a reconnect, the Xbox key can work again for up to a minute.
- **When you exit the app:** the keyboard goes back to normal mode. The Xbox key works again, and the Fn media keys work without the app.
- **Fn keys in driver mode:** the app sends the media keys printed on F1, F2, F3, F5, F6 and F7 (mute, volume down, volume up, previous, play/pause, next). Fn+F11 and Fn+F12 change the brightness. Fn+F9 (macro recording) and Fn+F10 (gaming mode) do nothing.
- **Mapped top mouse buttons:** the two top buttons on the mouse can be mapped only while the keyboard is in driver mode, so mapping one of them also turns the Xbox key off.

**Other**
- **Synapse:** if Synapse runs, it changes the lighting and the sleep timeouts back. The app shows a warning when it sees Synapse.
- **Settings take effect at once:** changes are sent right away. A changed sleep timeout is sent a moment after your last click; a green check mark beside it shows that the device saved it, or "asleep" shows that the device gets it when it wakes.
- **Small screens:** the settings window never grows past the screen. When it does not fit, for example on a 1080p laptop at 125% scale, it gets a scroll bar.
- **Asleep devices:** a device that sleeps cannot receive commands. Changes you make while it sleeps reach it when it wakes.

## Build from source

You need the [Visual Studio 2022 Build Tools](https://visualstudio.microsoft.com/visual-cpp-build-tools/) with the **Desktop development with C++** workload. Its CMake and Ninja are used. The build downloads [SDL 3](https://github.com/libsdl-org/SDL) and [Dear ImGui](https://github.com/ocornut/imgui) by itself.

```
cd native
build.cmd
```

The exe goes to `dist-native\TurretControl.exe`. It is one file and needs no runtime. `build.cmd` expects the Build Tools in their default folder.

## Credits

- [Dear ImGui](https://github.com/ocornut/imgui) (MIT) and [SDL 3](https://github.com/libsdl-org/SDL) (zlib) draw the settings window.
- The idea of putting the widget inside the taskbar comes from [BatTray](https://github.com/MertBak/battray) (MIT). No code was copied.
- The Razer command format is from [OpenRazer](https://github.com/openrazer/openrazer). The Turret's own commands were found by testing.

## License

[GPL-3.0](LICENSE).

Turret Control is an independent project. It is not made, supported or approved by Razer Inc. or Microsoft. Razer and Turret are trademarks of Razer Inc. Xbox is a trademark of Microsoft.
