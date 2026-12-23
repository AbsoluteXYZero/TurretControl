// [ZeroLabs] 2026-11-26 - Turret Control, native version: a tray app with a Dear ImGui settings window.
//
// Threads:
//   UI thread      SDL loop: the settings window and the tray window (SDL dispatches every message of the thread).
//   Device thread  every status check and every command to the Turret (Device).
//   Spectrum       the drawn Spectrum, about 10 static colors per second (SpectrumEngine).
//   Widget         the taskbar widget; a second thread measures the free room (TaskbarWidget).
//   Input bridge   raw input + low-level hooks for the Fn keys and the remaps (InputBridge).
//
// Test: TURRET_SHOTS=<folder> starts the window only (no device, no hooks, no tray, settings read but never
// written), saves main.bmp and the tray icon pictures there, and exits. TURRET_SHOTS_EFFECT=<effect key> shows the
// window with that effect selected.
#include "device.h"
#include "hid.h"
#include "input_bridge.h"
#include "log.h"
#include "settings.h"
#include "spectrum.h"
#include "tray.h"
#include "ui.h"
#include "widget.h"

#include <windows.h>
#include <objbase.h>

#include <algorithm>
// GDI+ uses min and max, which NOMINMAX removes.
namespace Gdiplus {
using std::max;
using std::min;
}  // namespace Gdiplus
#include <gdiplus.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cstdlib>
#include <filesystem>
#include <string>

namespace {

// [ZeroLabs] 2026-12-20 10:51 PM - added: taskbar widget
WidgetOptions WidgetOptionsFrom(const Settings& settings) {
    WidgetOptions options;
    options.enabled = settings.taskbarWidget;
    options.sizePercent = settings.widgetSize;
    // The widget limits each result to its own range (50% to 200%).
    options.numberPercent = settings.widgetNumberThickness * settings.widgetThickness / 100;
    options.glyphPercent = settings.widgetGlyphThickness * settings.widgetThickness / 100;
    options.barPercent = settings.widgetBarThickness * settings.widgetThickness / 100;
    options.glyphFollowsNumber = settings.widgetGlyphColor;
    return options;
}

int RunScreenshotTest(MainWindow& window, SettingsStore& store, const std::string& folder) {
    if (const char* effect = std::getenv("TURRET_SHOTS_EFFECT")) {
        std::string key = effect;
        store.Change([key](Settings& settings) { settings.effect = key; });
    }
    window.fakeView.keyboardText = "62%";
    window.fakeView.mouseText = "38%, charging";
    // [ZeroLabs] 2026-12-23 4:14 PM - added: battery states for the Battery section colors
    window.fakeView.keyboardIcon = {BatteryIcon::kOk, 62};
    window.fakeView.mouseIcon = {BatteryIcon::kCharging, 38};
    window.Show();

    for (int frame = 0; frame < 12; frame++) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            window.HandleEvent(event);
        }
        window.Frame();
    }
    window.SavePicture((std::filesystem::path(folder) / "main.bmp").string());

    // [ZeroLabs] 2026-11-26 - The mapping panel, both pages, with sample remaps (in memory only: the store is
    // read-only in this test).
    store.Change([](Settings& settings) {
        settings.buttonTop1 = "keys:179";
        settings.buttonSide2 = "keys:17,90";
        settings.keyRemaps = {"20=disabled", "163=keys:17,67", "122=keys:174"};
    });
    const char* const names[3] = {"panel_both.bmp", "panel_mouse.bmp", "panel_keyboard.bmp"};
    for (int page = 0; page < 3; page++) {
        window.OpenPanelNow(page);
        for (int frame = 0; frame < 12; frame++) {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                window.HandleEvent(event);
            }
            window.Frame();
        }
        window.SavePicture((std::filesystem::path(folder) / names[page]).string());
    }

    // [ZeroLabs] 2026-11-26 - The key recording dialog (Caps Lock, Ctrl+K "pressed").
    window.OpenPanelNow(0);
    window.OpenCaptureDialogNow(1000 + 0x14, "keys:17,75");
    for (int frame = 0; frame < 6; frame++) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            window.HandleEvent(event);
        }
        window.Frame();
    }
    window.SavePicture((std::filesystem::path(folder) / "capture_dialog.bmp").string());

    // [ZeroLabs] 2026-12-20 10:56 PM - added: taskbar widget dialog picture
    // (Last of the window pictures: the dialog stays open.)
    window.Show();
    window.OpenWidgetDialogNow();
    for (int frame = 0; frame < 12; frame++) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            window.HandleEvent(event);
        }
        window.Frame();
    }
    window.SavePicture((std::filesystem::path(folder) / "widget_dialog.bmp").string());

    // The tray icons in each state, as the taskbar shows them.
    struct Sample {
        const wchar_t* name;
        bool keyboard;
        BatteryIcon::Status status;
        int percent;
    };
    const Sample samples[] = {
        {L"icon_kb_62.png", true, BatteryIcon::kOk, 62},
        {L"icon_ms_38_charging.png", false, BatteryIcon::kCharging, 38},
        {L"icon_kb_12_warning.png", true, BatteryIcon::kOk, 12},
        {L"icon_ms_4_danger.png", false, BatteryIcon::kOk, 4},
        {L"icon_ms_asleep.png", false, BatteryIcon::kAsleep, 0},
        {L"icon_kb_missing.png", true, BatteryIcon::kMissing, 0},
        {L"icon_kb_100.png", true, BatteryIcon::kOk, 100},
    };
    for (const Sample& sample : samples) {
        BatteryIcon state;
        state.status = sample.status;
        state.percent = sample.percent;
        std::wstring path = (std::filesystem::path(folder) / sample.name).wstring();
        Tray::SaveIconPicture(sample.keyboard, state, path.c_str());
    }

    // [ZeroLabs] 2026-12-20 10:51 PM - added: taskbar widget pictures
    struct WidgetSample {
        const wchar_t* name;
        BatteryIcon keyboard;
        BatteryIcon mouse;
        int size;
        bool glyphColor;
        bool green;
        int number = 100;
        int glyph = 100;
        int bar = 100;
    };
    const WidgetSample widgetSamples[] = {
        {L"widget_82_47.png", {BatteryIcon::kOk, 82}, {BatteryIcon::kOk, 47}, 100, false, false},
        {L"widget_default_both_charging.png", {BatteryIcon::kCharging, 82}, {BatteryIcon::kCharging, 47}, 100, false, true, 100, 100, 70},
        {L"widget_default_mouse_charging.png", {BatteryIcon::kOk, 82}, {BatteryIcon::kCharging, 12}, 100, false, true, 100, 100, 70},
        {L"widget_default_both_charging_glyph.png", {BatteryIcon::kCharging, 82}, {BatteryIcon::kCharging, 47}, 100, true, true, 100, 100, 70},
        {L"widget_charging_low.png", {BatteryIcon::kCharging, 100}, {BatteryIcon::kOk, 12}, 100, false, false},
        {L"widget_charging_low_all_on.png", {BatteryIcon::kCharging, 100}, {BatteryIcon::kOk, 12}, 100, true, true},
        {L"widget_asleep_critical.png", {BatteryIcon::kAsleep, 0}, {BatteryIcon::kOk, 4}, 100, false, false},
        {L"widget_asleep_critical_glyph.png", {BatteryIcon::kAsleep, 0}, {BatteryIcon::kOk, 4}, 100, true, false},
        {L"widget_missing.png", {BatteryIcon::kMissing, 0}, {BatteryIcon::kMissing, 0}, 100, false, false},
        {L"widget_size_50.png", {BatteryIcon::kOk, 82}, {BatteryIcon::kOk, 47}, 50, false, false},
        {L"widget_size_150.png", {BatteryIcon::kOk, 82}, {BatteryIcon::kOk, 47}, 150, false, false},
        {L"widget_number_200.png", {BatteryIcon::kOk, 82}, {BatteryIcon::kOk, 4}, 100, false, false, 200},
        {L"widget_bar_200.png", {BatteryIcon::kOk, 82}, {BatteryIcon::kOk, 4}, 100, false, false, 100, 100, 200},
        {L"widget_glyph_200.png", {BatteryIcon::kOk, 82}, {BatteryIcon::kOk, 4}, 100, false, false, 100, 200},
    };
    Tray look;
    for (const WidgetSample& sample : widgetSamples) {
        look.SetChargingGreen(sample.green);
        WidgetOptions options;
        options.sizePercent = sample.size;
        options.numberPercent = sample.number;
        options.glyphPercent = sample.glyph;
        options.barPercent = sample.bar;
        options.glyphFollowsNumber = sample.glyphColor;
        std::wstring path = (std::filesystem::path(folder) / sample.name).wstring();
        TaskbarWidget::SavePicture(sample.keyboard, sample.mouse, options, path.c_str());
    }
    return 0;
}

}  // namespace

int main(int, char**) {
    const char* shots = std::getenv("TURRET_SHOTS");

    // Single instance: a second start exits. The PowerShell version uses the same name, so only one of the two runs.
    HANDLE mutex = nullptr;
    if (!shots) {
        mutex = CreateMutexW(nullptr, TRUE, L"Local\\ZeroLabs.TurretControl");
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            MessageBoxW(nullptr, L"Turret Control is already running. Exit it from its tray menu first.",
                        L"Turret Control", MB_OK | MB_ICONINFORMATION);
            return 0;
        }
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Gdiplus::GdiplusStartupInput gdiplusInput;
    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusInput, nullptr);

    SettingsStore store;
    store.readOnly = shots != nullptr;
    store.Load();

    // The window and taskbar icon from the exe's icon resource. (SDL3 is per-monitor DPI aware by itself.)
    SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON, "1");
    SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON_SMALL, "1");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        WriteLog(std::string("SDL: ") + SDL_GetError());
        return 1;
    }

    MainWindow window;
    if (!window.Create(store)) {
        SDL_Quit();
        return 1;
    }

    if (shots) {
        int result = RunScreenshotTest(window, store, shots);
        window.Destroy();
        SDL_Quit();
        Gdiplus::GdiplusShutdown(gdiplusToken);
        CoUninitialize();
        return result;
    }

    WriteLog("Turret Control (native) started.");
    MoveStartupShortcutToRunKey();
    TurretHid hid;
    SpectrumEngine spectrum(hid);
    InputBridge bridge;
    Device device(store, hid, spectrum, bridge);
    Tray tray;
    TaskbarWidget widget;
    bool running = true;

    tray.Create();
    device.onIcons = [&tray, &widget](const BatteryIcon& keyboard, const BatteryIcon& mouse) {
        tray.SetStatus(keyboard, mouse);
        widget.SetStatus(keyboard, mouse);
    };
    device.onBalloon = [&tray](const std::string& text, int level) { tray.ShowBalloon(text, level); };
    tray.onOpen = [&window] { window.Show(); };
    // [ZeroLabs] 2026-12-16 12:22 PM - added: tray left-click toggles the window (menu Open still only shows)
    tray.onToggle = [&window] { window.Toggle(); };
    tray.onResync = [&device] { device.RequestResync(); };
    tray.onReconnect = [&device] { device.RequestReconnect(); };
    tray.onExit = [&running] { running = false; };
    // [ZeroLabs] 2026-12-23 2:42 PM - added: sleep timeouts back before the PC sleeps
    tray.onSuspend = [&device] { device.RestoreTimeoutsNow(); };
    window.SetDevice(&device);
    // [ZeroLabs] 2026-12-20 10:51 PM - added: taskbar widget
    widget.onClick = [&tray] { tray.RequestToggle(); };
    widget.onMenu = [&tray] { tray.RequestMenu(); };
    widget.onShown = [&tray](bool shown) { tray.SetIconsVisible(!shown); };
    window.onLookChanged = [&tray, &widget](const Settings& settings) {
        tray.SetChargingGreen(settings.chargingGreen);
        widget.Configure(WidgetOptionsFrom(settings));
    };
    Settings startSettings = store.Get();
    tray.SetChargingGreen(startSettings.chargingGreen);
    widget.Start(WidgetOptionsFrom(startSettings));
    device.Start();

    while (running) {
        SDL_Event event;
        if (window.IsDrawing()) {
            // VSync paces the frames while the window is open.
            while (SDL_PollEvent(&event)) {
                window.HandleEvent(event);
            }
            window.Frame();
        } else {
            // Hidden: sleep until a message arrives (the tray's messages are dispatched while SDL waits).
            if (SDL_WaitEventTimeout(&event, 500)) {
                window.HandleEvent(event);
                while (SDL_PollEvent(&event)) {
                    window.HandleEvent(event);
                }
            }
        }
    }

    WriteLog("Turret Control (native) exiting.");
    window.Hide();
    // [ZeroLabs] 2026-12-20 10:51 PM - edited: the device and widget threads call the tray, so they stop first
    device.Stop();
    widget.Stop();
    tray.Destroy();
    window.Destroy();
    SDL_Quit();
    Gdiplus::GdiplusShutdown(gdiplusToken);
    CoUninitialize();
    if (mutex) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    return 0;
}
