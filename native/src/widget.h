// The taskbar widget: both batteries as a glyph, a percentage, and a bar that drains, in a small window inside the
// Windows taskbar, to the left of the tray. The idea of a layered child window of the taskbar is from BatTray
// (https://github.com/MertBak/battray, MIT license); no code is copied.
#pragma once
#include "device.h"

#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

constexpr int kMinWidgetSize = 50;
constexpr int kMaxWidgetSize = 150;
// [ZeroLabs] 2026-12-20 11:04 PM - added: number, glyph and bar thickness
constexpr int kMinWidgetThickness = 50;
constexpr int kMaxWidgetThickness = 200;

struct WidgetOptions {
    bool enabled = false;
    int sizePercent = 100;
    // Thickness, in percent: the number's font weight, the glyph's lines, and the bar's height.
    int numberPercent = 100;
    int glyphPercent = 100;
    int barPercent = 100;
    // The glyph takes its number's color (the warning and danger colors, and green while charging if that is on).
    bool glyphFollowsNumber = false;
};

class TaskbarWidget {
public:
    // Set these before Start(). They run on the widget's thread.
    std::function<void()> onClick;
    std::function<void()> onMenu;
    // True when the widget is on the taskbar; false when it is off or has no room (the tray icons then show).
    std::function<void(bool shown)> onShown;

    void Start(const WidgetOptions& options);
    void Stop();

    // Thread-safe.
    void Configure(const WidgetOptions& options);
    void SetStatus(const BatteryIcon& keyboard, const BatteryIcon& mouse);

    // The widget as a picture file at 225% display scale (a test of the drawing, no taskbar needed).
    static void SavePicture(const BatteryIcon& keyboard, const BatteryIcon& mouse, const WidgetOptions& options,
                            const wchar_t* path);

private:
    static LRESULT CALLBACK ControlProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK WidgetProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    void Run();
    void MeasureLoop();
    void Update();
    bool Place();
    bool Dock(HWND taskbar);
    void RemoveWindow();
    void ReportShown(bool shown);
    void RequestUpdate();

    std::thread thread_;
    std::thread measureThread_;
    std::atomic<HWND> control_{nullptr};

    // The widget's thread only.
    HWND window_ = nullptr;
    HWND taskbar_ = nullptr;
    std::wstring drawnKey_;
    int shown_ = -1;                        // -1 not reported yet, 0 no, 1 yes

    std::mutex lock_;
    std::condition_variable wake_;
    bool stopping_ = false;
    WidgetOptions options_;
    BatteryIcon keyboard_;
    BatteryIcon mouse_;
    // The right edge of the last button on the taskbar, in screen pixels. -1 while it is not known.
    int occupiedRight_ = -1;
};
