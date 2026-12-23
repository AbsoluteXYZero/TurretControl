// [ZeroLabs] 2026-11-26 - Tray icons, balloons, menu, and the Startup shortcut.
#include "tray.h"
#include "log.h"

#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
// GDI+ uses min and max, which NOMINMAX removes.
namespace Gdiplus {
using std::max;
using std::min;
}  // namespace Gdiplus
#include <gdiplus.h>

#include "battery_look.h"

#include <atomic>
#include <cmath>
#include <filesystem>
#include <memory>

namespace {

constexpr UINT kTrayCallback = WM_APP + 1;
constexpr UINT kStatusChanged = WM_APP + 2;
constexpr UINT kBalloonPending = WM_APP + 3;
// [ZeroLabs] 2026-12-20 10:51 PM - added: messages from the taskbar widget
constexpr UINT kIconsVisible = WM_APP + 4;
constexpr UINT kToggleRequest = WM_APP + 5;
constexpr UINT kMenuRequest = WM_APP + 6;
constexpr UINT_PTR kBalloonIconTimer = 1;
constexpr UINT kBalloonIconMs = 30000;
constexpr UINT kKeyboardIconId = 1;
constexpr UINT kMouseIconId = 2;

// [ZeroLabs] 2026-12-21 8:53 PM - edited: added Open log folder
enum MenuCommand { kMenuOpen = 1, kMenuResync, kMenuReconnect, kMenuExit, kMenuOpenLog };

// Battery color levels: white above 15%, warning from 6% to 15%, danger at 5% or less.
constexpr int kWarningPercent = 15;
constexpr int kDangerPercent = 5;

Tray* g_tray = nullptr;

std::atomic<bool> g_chargingGreen{false};

}  // namespace

// [ZeroLabs] 2026-12-20 10:51 PM - edited: shared with the taskbar widget
bool ChargingGreen() {
    return g_chargingGreen;
}

bool LightTaskbar() {
    DWORD value = 0;
    DWORD size = sizeof value;
    LSTATUS result = RegGetValueW(HKEY_CURRENT_USER,
                                  L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                                  L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
    return result == ERROR_SUCCESS && value == 1;
}

// [ZeroLabs] 2026-12-20 10:51 PM - edited: green while charging is a setting
// White numbers on a dark taskbar. A light taskbar gets near-black so the numbers stay readable. With the setting on,
// charging is green, ahead of the warning and danger colors; with it off, a charging device has its level's color.
void IconColors(const BatteryIcon& state, Gdiplus::Color& label, Gdiplus::Color& number) {
    bool light = LightTaskbar();
    Gdiplus::Color normal = light ? Gdiplus::Color(26, 26, 26) : Gdiplus::Color(255, 255, 255);
    Gdiplus::Color warning = light ? Gdiplus::Color(176, 112, 0) : Gdiplus::Color(255, 185, 0);
    Gdiplus::Color danger = light ? Gdiplus::Color(197, 15, 31) : Gdiplus::Color(255, 77, 79);
    Gdiplus::Color muted = light ? Gdiplus::Color(110, 110, 110) : Gdiplus::Color(150, 150, 150);
    Gdiplus::Color charging = light ? Gdiplus::Color(16, 124, 16) : Gdiplus::Color(108, 203, 95);

    label = normal;
    number = normal;
    bool isCharging = state.status == BatteryIcon::kCharging;
    if (isCharging && ChargingGreen()) {
        number = charging;
    } else if (state.status != BatteryIcon::kOk && !isCharging) {
        number = muted;
    } else if (state.percent <= kDangerPercent) {
        number = danger;
    } else if (state.percent <= kWarningPercent) {
        number = warning;
    }
}

// A font family, or Segoe UI when the font is missing (Windows 10 has no Segoe UI Variable).
std::unique_ptr<Gdiplus::FontFamily> Family(const wchar_t* name) {
    auto family = std::make_unique<Gdiplus::FontFamily>(name);
    if (family->GetLastStatus() != Gdiplus::Ok) {
        family = std::make_unique<Gdiplus::FontFamily>(L"Segoe UI");
    }
    return family;
}

namespace {

int SmallIconSize() {
    return GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForSystem());
}

Gdiplus::RectF TextBounds(const wchar_t* text, const Gdiplus::FontFamily& family, int style) {
    // Winding fill: some fonts have overlapping glyph outlines, and the alternate fill rule leaves the overlaps empty.
    Gdiplus::GraphicsPath path(Gdiplus::FillModeWinding);
    path.AddString(text, -1, &family, style, 100.0f, Gdiplus::PointF(0, 0), Gdiplus::StringFormat::GenericTypographic());
    Gdiplus::RectF bounds;
    path.GetBounds(&bounds);
    return bounds;
}

// Draws the text as a path, scaled to the largest size that fits the area, and centered in it. scaleText gives the
// size from another text (so "KB" and "MS" match); scaleHeightText adds another text's height to the sizing.
void FittedText(Gdiplus::Graphics& graphics, const Gdiplus::Color& color, const wchar_t* text, const wchar_t* fontName,
                bool regular, float areaLeft, float areaTop, float areaWidth, float areaHeight,
                const wchar_t* scaleText = nullptr, const wchar_t* scaleHeightText = nullptr) {
    auto family = Family(fontName);
    // Bold when the family has a bold face and regular is not asked for (a family like "Segoe UI Semibold" is
    // already heavy).
    int style = Gdiplus::FontStyleRegular;
    if (!regular && family->IsStyleAvailable(Gdiplus::FontStyleBold)) {
        style = Gdiplus::FontStyleBold;
    }

    Gdiplus::GraphicsPath path(Gdiplus::FillModeWinding);
    path.AddString(text, -1, family.get(), style, 100.0f, Gdiplus::PointF(0, 0),
                   Gdiplus::StringFormat::GenericTypographic());
    Gdiplus::RectF bounds;
    path.GetBounds(&bounds);

    Gdiplus::RectF scaleBounds = bounds;
    if (scaleText) {
        scaleBounds = TextBounds(scaleText, *family, style);
    }
    if (scaleHeightText) {
        Gdiplus::RectF heightBounds = TextBounds(scaleHeightText, *family, style);
        float top = std::min(scaleBounds.GetTop(), heightBounds.GetTop());
        float bottom = std::max(scaleBounds.GetBottom(), heightBounds.GetBottom());
        scaleBounds = Gdiplus::RectF(scaleBounds.X, top, scaleBounds.Width, bottom - top);
    }
    if (scaleBounds.Width <= 0 || scaleBounds.Height <= 0) {
        return;
    }

    float scale = std::min(areaWidth / scaleBounds.Width, areaHeight / scaleBounds.Height);
    float offsetX = areaLeft + (areaWidth - bounds.Width * scale) / 2;
    float offsetY = areaTop + (areaHeight - scaleBounds.Height * scale) / 2;

    // Applied right to left: move to the origin, scale, then move into the area.
    Gdiplus::Matrix matrix;
    matrix.Translate(offsetX, offsetY);
    matrix.Scale(scale, scale);
    matrix.Translate(-bounds.X, -scaleBounds.Y);
    path.Transform(&matrix);

    Gdiplus::SolidBrush brush(color);
    graphics.FillPath(&brush, &path);
}

// Returns the wider of two texts in a font, measured from their glyph outlines.
const wchar_t* WiderText(const wchar_t* first, const wchar_t* second, const wchar_t* fontName) {
    auto family = Family(fontName);
    float firstWidth = TextBounds(first, *family, Gdiplus::FontStyleRegular).Width;
    float secondWidth = TextBounds(second, *family, Gdiplus::FontStyleRegular).Width;
    return firstWidth >= secondWidth ? first : second;
}

std::unique_ptr<Gdiplus::Bitmap> DrawBatteryIcon(bool keyboard, const BatteryIcon& state) {
    int size = SmallIconSize();
    auto bitmap = std::make_unique<Gdiplus::Bitmap>(size, size, PixelFormat32bppARGB);
    Gdiplus::Graphics graphics(bitmap.get());
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.Clear(Gdiplus::Color(0, 0, 0, 0));

    Gdiplus::Color labelColor;
    Gdiplus::Color numberColor;
    IconColors(state, labelColor, numberColor);

    // "--" when the device does not answer (asleep or off), "?" when the receiver is not found.
    std::wstring text = std::to_wstring(state.percent);
    if (state.status == BatteryIcon::kAsleep) {
        text = L"--";
    }
    if (state.status == BatteryIcon::kMissing) {
        text = L"?";
    }

    // The taskbar clock's font (Windows 11): Segoe UI Variable, Text style, regular weight. The variable font's
    // semibold draws at regular weight through GDI+, so the label uses the classic Segoe UI Semibold.
    const wchar_t* numberFont = L"Segoe UI Variable Text";
    const wchar_t* labelFont = L"Segoe UI Semibold";

    // Two rows: the number fills the top 56% across the full width, a 6% gap, then "KB" or "MS" in the bottom 38%.
    float numberHeight = std::round(size * 0.56f);
    float rowGap = std::max(1.0f, std::round(size * 0.06f));
    float labelTop = numberHeight + rowGap;
    float labelHeight = size - labelTop;
    const wchar_t* label = keyboard ? L"KB" : L"MS";

    FittedText(graphics, numberColor, text.c_str(), numberFont, true, 0, 0, float(size), numberHeight);
    // Both labels use the width of the wider label and the height of both together, so the two icons match.
    const wchar_t* widerLabel = WiderText(L"KB", L"MS", labelFont);
    FittedText(graphics, labelColor, label, labelFont, false, 0, labelTop, float(size), labelHeight, widerLabel,
               L"KBMS");
    return bitmap;
}

}  // namespace

bool EncoderClsid(const wchar_t* mimeType, CLSID* clsid) {
    UINT count = 0;
    UINT bytes = 0;
    Gdiplus::GetImageEncodersSize(&count, &bytes);
    if (bytes == 0) {
        return false;
    }
    std::vector<BYTE> buffer(bytes);
    auto* encoders = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buffer.data());
    Gdiplus::GetImageEncoders(count, bytes, encoders);
    for (UINT i = 0; i < count; i++) {
        if (wcscmp(encoders[i].MimeType, mimeType) == 0) {
            *clsid = encoders[i].Clsid;
            return true;
        }
    }
    return false;
}

namespace {

std::wstring StartupShortcutPath() {
    PWSTR startup = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Startup, 0, nullptr, &startup))) {
        path = std::wstring(startup) + L"\\Turret Control.lnk";
    }
    CoTaskMemFree(startup);
    return path;
}

// Dark tray menu: uxtheme ordinals 135 (SetPreferredAppMode) and 136 (FlushMenuThemes). Not documented, but stable
// since Windows 10 1903; nothing happens if they are missing.
void AllowDarkMenus() {
    HMODULE uxtheme = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!uxtheme) {
        return;
    }
    using SetPreferredAppMode = int(WINAPI*)(int);
    using FlushMenuThemes = void(WINAPI*)();
    auto setMode = reinterpret_cast<SetPreferredAppMode>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(135)));
    auto flush = reinterpret_cast<FlushMenuThemes>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(136)));
    if (setMode) {
        setMode(1);     // AllowDark: follow the Windows app theme
    }
    if (flush) {
        flush();
    }
}

}  // namespace

std::wstring Widen(const std::string& text) {
    if (text.empty()) {
        return std::wstring();
    }
    int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
    std::wstring wide(length, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), wide.data(), length);
    return wide;
}

std::string Narrow(const std::wstring& text) {
    if (text.empty()) {
        return std::string();
    }
    int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string narrow(length, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), narrow.data(), length, nullptr, nullptr);
    return narrow;
}

// [ZeroLabs] 2026-11-26 - Start with Windows: a "Turret Control" value under HKCU\...\Run, as MonitorGuard does (one
// registry value, no shortcut file). Task Manager's Startup apps list shows it and can turn it off.
namespace {
const wchar_t* const kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const wchar_t* const kRunValue = L"Turret Control";
}  // namespace

bool StartWithWindowsEnabled() {
    DWORD size = 0;
    LSTATUS result = RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr, nullptr, &size);
    return result == ERROR_SUCCESS;
}

void SetStartWithWindows(bool enabled) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) {
        WriteLog("Cannot open the Run key.");
        return;
    }
    if (enabled) {
        wchar_t exePath[MAX_PATH];
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        std::wstring command = L"\"" + std::wstring(exePath) + L"\"";
        DWORD bytes = static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t));
        RegSetValueExW(key, kRunValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()), bytes);
    } else {
        RegDeleteValueW(key, kRunValue);
    }
    RegCloseKey(key);
}

// The PowerShell version used a "Turret Control.lnk" in the Startup folder. If it is there, it becomes the Run value
// (pointing at this exe) and the shortcut is deleted, so the app cannot start twice at sign-in.
void MoveStartupShortcutToRunKey() {
    std::wstring shortcutPath = StartupShortcutPath();
    std::error_code ignored;
    if (shortcutPath.empty() || !std::filesystem::exists(shortcutPath, ignored)) {
        return;
    }
    SetStartWithWindows(true);
    if (StartWithWindowsEnabled()) {
        DeleteFileW(shortcutPath.c_str());
        WriteLog("Startup shortcut replaced by the Run registry value.");
    }
}

void Tray::SaveIconPicture(bool keyboard, const BatteryIcon& state, const wchar_t* path) {
    auto bitmap = DrawBatteryIcon(keyboard, state);
    CLSID png;
    if (EncoderClsid(L"image/png", &png)) {
        bitmap->Save(path, &png, nullptr);
    }
}

bool Tray::Create() {
    g_tray = this;
    AllowDarkMenus();

    WNDCLASSW windowClass = {};
    windowClass.lpfnWndProc = WindowProc;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.lpszClassName = L"TurretControlTray";
    RegisterClassW(&windowClass);
    // A normal (never shown) window, not a message-only one: only top-level windows get "TaskbarCreated".
    window_ = CreateWindowExW(0, windowClass.lpszClassName, L"Turret Control tray", WS_POPUP, 0, 0, 0, 0, nullptr,
                              nullptr, windowClass.hInstance, nullptr);
    if (!window_) {
        return false;
    }
    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    AddIcons();
    return true;
}

void Tray::Destroy() {
    if (!window_) {
        return;
    }
    for (UINT id : {kKeyboardIconId, kMouseIconId}) {
        NOTIFYICONDATAW data = {};
        data.cbSize = sizeof data;
        data.hWnd = window_;
        data.uID = id;
        Shell_NotifyIconW(NIM_DELETE, &data);
    }
    DestroyWindow(window_);
    window_ = nullptr;
    if (keyboardIcon_) {
        DestroyIcon(keyboardIcon_);
    }
    if (mouseIcon_) {
        DestroyIcon(mouseIcon_);
    }
    keyboardIcon_ = nullptr;
    mouseIcon_ = nullptr;
    g_tray = nullptr;
}

void Tray::SetStatus(const BatteryIcon& keyboard, const BatteryIcon& mouse) {
    {
        std::lock_guard<std::mutex> guard(lock_);
        keyboard_ = keyboard;
        mouse_ = mouse;
    }
    PostMessageW(window_, kStatusChanged, 0, 0);
}

void Tray::ShowBalloon(const std::string& text, int level) {
    {
        std::lock_guard<std::mutex> guard(lock_);
        balloons_.emplace_back(text, level);
    }
    PostMessageW(window_, kBalloonPending, 0, 0);
}

// [ZeroLabs] 2026-12-20 10:51 PM - edited: icons can be added and removed
void Tray::AddIcon(UINT id) {
    NOTIFYICONDATAW data = {};
    data.cbSize = sizeof data;
    data.hWnd = window_;
    data.uID = id;
    data.uFlags = NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    data.uCallbackMessage = kTrayCallback;
    wcscpy_s(data.szTip, id == kMouseIconId ? L"Turret mouse" : L"Turret keyboard");
    Shell_NotifyIconW(NIM_ADD, &data);
    data.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &data);
}

void Tray::RemoveIcon(UINT id) {
    NOTIFYICONDATAW data = {};
    data.cbSize = sizeof data;
    data.hWnd = window_;
    data.uID = id;
    Shell_NotifyIconW(NIM_DELETE, &data);
}

// The mouse icon is added first, so the keyboard icon sits to its left in the tray.
void Tray::AddIcons() {
    keyboardKey_.clear();
    mouseKey_.clear();
    AddIcon(kMouseIconId);
    AddIcon(kKeyboardIconId);
    RefreshIcons();
}

// [ZeroLabs] 2026-12-20 10:51 PM - added: calls from the taskbar widget
void Tray::SetIconsVisible(bool visible) {
    PostMessageW(window_, kIconsVisible, visible ? 1 : 0, 0);
}

void Tray::RequestToggle() {
    PostMessageW(window_, kToggleRequest, 0, 0);
}

void Tray::RequestMenu() {
    PostMessageW(window_, kMenuRequest, 0, 0);
}

void Tray::SetChargingGreen(bool on) {
    g_chargingGreen = on;
    PostMessageW(window_, kStatusChanged, 0, 0);
}

void Tray::ApplyIconsVisible(bool visible) {
    if (visible == iconsVisible_) {
        return;
    }
    RemoveBalloonIcon();
    iconsVisible_ = visible;
    if (visible) {
        AddIcons();
    } else {
        RemoveIcon(kMouseIconId);
        RemoveIcon(kKeyboardIconId);
    }
}

// Windows shows a notification only for an icon that is in the tray. While the widget replaces the icons, the
// keyboard icon is added for the notification and removed after it.
void Tray::RemoveBalloonIcon() {
    if (!balloonIconAdded_) {
        return;
    }
    balloonIconAdded_ = false;
    KillTimer(window_, kBalloonIconTimer);
    RemoveIcon(kKeyboardIconId);
}

// Redraws an icon only when its content changes. The old icon handle is destroyed to avoid a leak.
void Tray::RefreshIcons() {
    BatteryIcon keyboard;
    BatteryIcon mouse;
    {
        std::lock_guard<std::mutex> guard(lock_);
        keyboard = keyboard_;
        mouse = mouse_;
    }
    bool light = LightTaskbar();
    int size = SmallIconSize();

    auto refresh = [&](bool isKeyboard, const BatteryIcon& state, HICON& icon, std::wstring& key, UINT id) {
        std::wstring newKey = std::to_wstring(state.status) + L"|" + std::to_wstring(state.percent) + L"|" +
                              std::to_wstring(light) + L"|" + std::to_wstring(size) + L"|" +
                              std::to_wstring(ChargingGreen());
        if (newKey == key) {
            return;
        }
        auto bitmap = DrawBatteryIcon(isKeyboard, state);
        HICON newIcon = nullptr;
        bitmap->GetHICON(&newIcon);

        NOTIFYICONDATAW data = {};
        data.cbSize = sizeof data;
        data.hWnd = window_;
        data.uID = id;
        data.uFlags = NIF_ICON;
        data.hIcon = newIcon;
        Shell_NotifyIconW(NIM_MODIFY, &data);

        if (icon) {
            DestroyIcon(icon);
        }
        icon = newIcon;
        key = newKey;
    };
    refresh(true, keyboard, keyboardIcon_, keyboardKey_, kKeyboardIconId);
    refresh(false, mouse, mouseIcon_, mouseKey_, kMouseIconId);
}

void Tray::ShowPendingBalloons() {
    std::deque<std::pair<std::string, int>> pending;
    {
        std::lock_guard<std::mutex> guard(lock_);
        pending.swap(balloons_);
    }
    // [ZeroLabs] 2026-12-20 10:51 PM - added: notifications while the icons are hidden
    if (!pending.empty() && !iconsVisible_) {
        if (!balloonIconAdded_) {
            balloonIconAdded_ = true;
            AddIcon(kKeyboardIconId);
            keyboardKey_.clear();
            RefreshIcons();
        }
        SetTimer(window_, kBalloonIconTimer, kBalloonIconMs, nullptr);
    }
    for (const auto& [text, level] : pending) {
        NOTIFYICONDATAW data = {};
        data.cbSize = sizeof data;
        data.hWnd = window_;
        data.uID = kKeyboardIconId;
        data.uFlags = NIF_INFO;
        wcscpy_s(data.szInfoTitle, L"Turret Control");
        wcsncpy_s(data.szInfo, Widen(text).c_str(), _TRUNCATE);
        data.dwInfoFlags = NIIF_INFO;
        if (level == 1) {
            data.dwInfoFlags = NIIF_WARNING;
        }
        if (level == 2) {
            data.dwInfoFlags = NIIF_ERROR;
        }
        Shell_NotifyIconW(NIM_MODIFY, &data);
    }
}

void Tray::ShowMenu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kMenuOpen, L"Open Turret Control");
    AppendMenuW(menu, MF_STRING, kMenuResync, L"Resync lighting now");
    AppendMenuW(menu, MF_STRING, kMenuReconnect, L"Reconnect and apply all settings");
    // [ZeroLabs] 2026-12-21 8:53 PM - added: opens the folder of log.txt and settings.json
    AppendMenuW(menu, MF_STRING, kMenuOpenLog, L"Open log folder");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuExit, L"Exit");
    SetMenuDefaultItem(menu, kMenuOpen, FALSE);

    POINT cursor;
    GetCursorPos(&cursor);
    // The menu closes on a click outside only when its window is in the foreground.
    SetForegroundWindow(window_);
    UINT command = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, cursor.x, cursor.y,
                                    window_, nullptr);
    DestroyMenu(menu);

    if (command == kMenuOpen && onOpen) {
        onOpen();
    } else if (command == kMenuResync && onResync) {
        onResync();
    } else if (command == kMenuReconnect && onReconnect) {
        onReconnect();
    } else if (command == kMenuOpenLog) {
        // [ZeroLabs] 2026-12-21 8:53 PM - added: opens the folder of log.txt and settings.json
        std::wstring folder = AppDataFolder().wstring();
        ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else if (command == kMenuExit && onExit) {
        onExit();
    }
}

LRESULT CALLBACK Tray::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    Tray* tray = g_tray;
    if (tray) {
        if (message == tray->taskbarCreated_ && message != 0) {
            // Explorer restarted: the icons are gone, add them again.
            // [ZeroLabs] 2026-12-20 10:51 PM - edited: not while the widget replaces them
            if (tray->iconsVisible_) {
                tray->AddIcons();
            }
            return 0;
        }
        if (message == kStatusChanged) {
            tray->RefreshIcons();
            return 0;
        }
        if (message == kBalloonPending) {
            tray->ShowPendingBalloons();
            return 0;
        }
        // [ZeroLabs] 2026-12-20 10:51 PM - added: messages from the taskbar widget
        if (message == kIconsVisible) {
            tray->ApplyIconsVisible(wParam != 0);
            return 0;
        }
        if (message == kToggleRequest) {
            if (tray->onToggle) {
                tray->onToggle();
            }
            return 0;
        }
        if (message == kMenuRequest) {
            tray->ShowMenu();
            return 0;
        }
        if (message == WM_TIMER && wParam == kBalloonIconTimer) {
            tray->RemoveBalloonIcon();
            return 0;
        }
        if (message == kTrayCallback) {
            UINT event = LOWORD(lParam);
            // [ZeroLabs] 2026-12-16 12:22 PM - edited: left-click toggles instead of only opening
            if (event == WM_LBUTTONUP && tray->onToggle) {
                tray->onToggle();
            } else if (event == WM_CONTEXTMENU) {
                tray->ShowMenu();
            }
            return 0;
        }
        // [ZeroLabs] 2026-12-23 2:42 PM - added: the user's sleep timeouts go back before the PC sleeps
        if (message == WM_POWERBROADCAST && wParam == PBT_APMSUSPEND) {
            if (tray->onSuspend) {
                tray->onSuspend();
            }
            return TRUE;
        }
        if (message == WM_SETTINGCHANGE || message == WM_DPICHANGED) {
            // The taskbar theme or the icon size can change.
            tray->RefreshIcons();
        }
    }
    return DefWindowProcW(window, message, wParam, lParam);
}
