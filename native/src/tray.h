// [ZeroLabs] 2026-11-26 - Tray: the keyboard and mouse battery icons, the low-battery balloons, and the menu. Port of
// the PowerShell version's icons (the approved "rows" layout: the number in the top 56%, "KB"/"MS" below).
#pragma once
#include "device.h"

#include <windows.h>

#include <deque>
#include <functional>
#include <mutex>
#include <string>

class Tray {
public:
    // Runs on the UI thread (the SDL loop dispatches the tray window's messages).
    bool Create();
    void Destroy();

    // Thread-safe: the device thread calls these, and the UI thread draws the result.
    void SetStatus(const BatteryIcon& keyboard, const BatteryIcon& mouse);
    void ShowBalloon(const std::string& text, int level);
    // [ZeroLabs] 2026-12-20 10:51 PM - added: calls from the taskbar widget
    void SetIconsVisible(bool visible);
    void RequestToggle();
    void RequestMenu();
    // Green while charging, for the tray icons and the taskbar widget.
    void SetChargingGreen(bool on);

    std::function<void()> onOpen;
    // [ZeroLabs] 2026-12-16 12:22 PM - added: left-click on an icon (the menu's Open uses onOpen)
    std::function<void()> onToggle;
    std::function<void()> onResync;
    std::function<void()> onReconnect;
    // [ZeroLabs] 2026-12-23 2:42 PM - added: runs before the PC sleeps
    std::function<void()> onSuspend;
    std::function<void()> onExit;

    // A battery icon as a bitmap file (a test of the drawing, no tray needed).
    static void SaveIconPicture(bool keyboard, const BatteryIcon& state, const wchar_t* path);

private:
    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    void AddIcons();
    void AddIcon(UINT id);
    void RemoveIcon(UINT id);
    void ApplyIconsVisible(bool visible);
    void RemoveBalloonIcon();
    void RefreshIcons();
    void ShowPendingBalloons();
    void ShowMenu();

    HWND window_ = nullptr;
    UINT taskbarCreated_ = 0;
    HICON keyboardIcon_ = nullptr;
    HICON mouseIcon_ = nullptr;
    // [ZeroLabs] 2026-12-20 10:51 PM - added: hidden icons while the widget shows
    bool iconsVisible_ = true;
    bool balloonIconAdded_ = false;
    std::wstring keyboardKey_;
    std::wstring mouseKey_;

    std::mutex lock_;
    BatteryIcon keyboard_;
    BatteryIcon mouse_;
    std::deque<std::pair<std::string, int>> balloons_;
};

// Start with Windows: a "Turret Control" value under HKCU\Software\Microsoft\Windows\CurrentVersion\Run.
bool StartWithWindowsEnabled();
void SetStartWithWindows(bool enabled);
// Converts the PowerShell version's Startup folder shortcut, if there is one, to the Run value.
void MoveStartupShortcutToRunKey();

// UTF-8 <-> UTF-16.
std::wstring Widen(const std::string& text);
std::string Narrow(const std::wstring& text);
