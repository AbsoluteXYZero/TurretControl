# Turret Control

A small Windows app for the **Razer Turret for Xbox** (wireless keyboard and mouse). It replaces Razer Synapse for this device. You do not need Synapse or any Razer driver.

It shows both batteries in a widget on the taskbar. It also controls the lighting, the sleep timeouts, DPI, the polling rate and button mapping, and it can turn off the Xbox key.

![The taskbar widget](docs/images/widget-taskbar.png)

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
- **Button mapping:** give the four extra mouse buttons and any keyboard key (except Fn and the Xbox key) a new job: a key, a key combination, a mouse button, a media key, or nothing.
- **Start with Windows**, from the settings window.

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

The app keeps its settings and a log in `%APPDATA%\TurretControl` (`settings.json` and `log.txt`).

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
