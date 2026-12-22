// [ZeroLabs] 2026-11-26 - Input bridge. Same rules as the PowerShell version (Fn byte fix of 2026-11-26 included).
#include "input_bridge.h"

#include <cwctype>
#include <string>

InputBridge* InputBridge::instance_ = nullptr;

namespace {

// Fn + F-key -> media virtual key (0 = swallow only). F11/F12 change the app's brightness instead.
int MediaKeyFor(int vk) {
    switch (vk) {
        case 0x70: return 0xAD;   // F1  -> volume mute
        case 0x71: return 0xAE;   // F2  -> volume down
        case 0x72: return 0xAF;   // F3  -> volume up
        case 0x73: return 0;      // F4  -> nothing printed on the key
        case 0x74: return 0xB1;   // F5  -> previous track
        case 0x75: return 0xB3;   // F6  -> play/pause
        case 0x76: return 0xB0;   // F7  -> next track
        case 0x77: return 0;      // F8  -> nothing printed on the key
        case 0x78: return 0;      // F9  -> macro record (not supported)
        case 0x79: return 0;      // F10 -> gaming mode (not supported)
        default: return -1;       // not an Fn key
    }
}

constexpr int kF11 = 0x7A;
constexpr int kF12 = 0x7B;

// Media, navigation and right-side modifier keys are "extended" keys; letters and digits are not.
bool IsExtendedKey(int vk) {
    bool media = vk >= 0xA6 && vk <= 0xB7;
    bool navigation = vk >= 0x21 && vk <= 0x2E;
    bool rightModifier = vk == 0xA3 || vk == 0xA5;
    return media || navigation || rightModifier;
}

}  // namespace

InputBridge::InputBridge() {
    instance_ = this;
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    thread_ = std::thread([this, ready] {
        threadId_ = GetCurrentThreadId();
        SetEvent(ready);
        Run();
    });
    WaitForSingleObject(ready, 5000);
    CloseHandle(ready);
}

InputBridge::~InputBridge() {
    if (thread_.joinable()) {
        PostThreadMessageW(threadId_, WM_QUIT, 0, 0);
        thread_.join();
    }
    instance_ = nullptr;
}

void InputBridge::Run() {
    WNDCLASSW windowClass = {};
    windowClass.lpfnWndProc = WindowProc;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.lpszClassName = L"TurretControlInputBridge";
    RegisterClassW(&windowClass);
    window_ = CreateWindowExW(0, windowClass.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                              windowClass.hInstance, nullptr);

    // All of usage page 0x01 except mice and keyboards: the Fn/top-button report is on a page-0x01, usage-0
    // collection.
    RAWINPUTDEVICE devices[3] = {};
    devices[0].usUsagePage = 0x01;
    devices[0].usUsage = 0;
    devices[0].dwFlags = RIDEV_PAGEONLY | RIDEV_INPUTSINK;
    devices[0].hwndTarget = window_;
    devices[1].usUsagePage = 0x01;
    devices[1].usUsage = 0x02;
    devices[1].dwFlags = RIDEV_EXCLUDE;
    devices[2].usUsagePage = 0x01;
    devices[2].usUsage = 0x06;
    devices[2].dwFlags = RIDEV_EXCLUDE;
    RegisterRawInputDevices(devices, 3, sizeof(RAWINPUTDEVICE));

    keyHook_ = SetWindowsHookExW(WH_KEYBOARD_LL, KeyHook, GetModuleHandleW(nullptr), 0);
    mouseHook_ = SetWindowsHookExW(WH_MOUSE_LL, MouseHook, GetModuleHandleW(nullptr), 0);

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    if (keyHook_) {
        UnhookWindowsHookEx(keyHook_);
    }
    if (mouseHook_) {
        UnhookWindowsHookEx(mouseHook_);
    }
    DestroyWindow(window_);
}

LRESULT CALLBACK InputBridge::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INPUT && instance_) {
        instance_->OnRawInput(reinterpret_cast<HRAWINPUT>(lParam));
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

LRESULT CALLBACK InputBridge::KeyHook(int code, WPARAM wParam, LPARAM lParam) {
    return instance_->OnKey(code, wParam, lParam);
}

LRESULT CALLBACK InputBridge::MouseHook(int code, WPARAM wParam, LPARAM lParam) {
    return instance_->OnMouse(code, wParam, lParam);
}

void InputBridge::SetButtonAction(int button, const Action& action) {
    if (button < 0 || button > 3) {
        return;
    }
    std::lock_guard<std::mutex> guard(sync_);
    buttons_[button] = action;
}

void InputBridge::ClearKeyRemaps() {
    std::lock_guard<std::mutex> guard(sync_);
    keyRemaps_.clear();
}

// [ZeroLabs] 2026-11-26 - Stored as given: the keyboard picture sends the exact key (left and right Ctrl, Shift and
// Alt are separate keys). A remap saved with a generic key (0x10-0x12) still covers both sides, see GetKeyRemap.
void InputBridge::AddKeyRemap(int fromKey, const Action& action) {
    std::lock_guard<std::mutex> guard(sync_);
    keyRemaps_[fromKey] = action;
}

// Left/right Ctrl, Shift and Alt count as one key: the recorder reports the generic key, the hook the left/right one.
int InputBridge::NormalizeKey(int vk) {
    if (vk == VK_LSHIFT || vk == VK_RSHIFT) {
        return VK_SHIFT;
    }
    if (vk == VK_LCONTROL || vk == VK_RCONTROL) {
        return VK_CONTROL;
    }
    if (vk == VK_LMENU || vk == VK_RMENU) {
        return VK_MENU;
    }
    return vk;
}

// [ZeroLabs] 2026-11-26 - The exact key first (for example right Ctrl), then the generic key (Ctrl).
bool InputBridge::GetKeyRemap(int vk, Action& action) {
    std::lock_guard<std::mutex> guard(sync_);
    auto found = keyRemaps_.find(vk);
    if (found == keyRemaps_.end()) {
        found = keyRemaps_.find(NormalizeKey(vk));
    }
    if (found == keyRemaps_.end()) {
        return false;
    }
    action = found->second;
    return true;
}

InputBridge::Action InputBridge::GetButtonAction(int button) {
    std::lock_guard<std::mutex> guard(sync_);
    return buttons_[button];
}

bool InputBridge::IsBridgeDevice(HANDLE device) {
    auto found = bridgeDevices_.find(device);
    if (found != bridgeDevices_.end()) {
        return found->second;
    }
    UINT size = 0;
    GetRawInputDeviceInfoW(device, RIDI_DEVICENAME, nullptr, &size);
    std::wstring name(size + 1, L'\0');
    GetRawInputDeviceInfoW(device, RIDI_DEVICENAME, name.data(), &size);
    for (wchar_t& c : name) {
        c = static_cast<wchar_t>(std::towupper(c));
    }
    bool result = name.find(L"VID_1532&PID_0904&MI_01&COL04") != std::wstring::npos;
    bridgeDevices_[device] = result;
    return result;
}

void InputBridge::OnRawInput(HRAWINPUT rawInput) {
    UINT size = 0;
    GetRawInputData(rawInput, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER));
    std::vector<BYTE> buffer(size);
    if (GetRawInputData(rawInput, RID_INPUT, buffer.data(), &size, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1)) {
        return;
    }
    const RAWINPUT* input = reinterpret_cast<const RAWINPUT*>(buffer.data());
    if (input->header.dwType != RIM_TYPEHID || !IsBridgeDevice(input->header.hDevice)) {
        return;
    }
    DWORD reportSize = input->data.hid.dwSizeHid;
    const BYTE* report = input->data.hid.bRawData;
    if (reportSize < 2 || report[0] != 0x04) {
        return;
    }

    // The bytes after the report ID are codes of the keys held (Fn = 01, top buttons = 20 and 21), not bit flags.
    // A bit test made top button 2 (21) act as Fn.
    bool fnHeld = false;
    bool top1Held = false;
    bool top2Held = false;
    for (DWORD i = 1; i < reportSize; i++) {
        if (report[i] == 0x01) {
            fnHeld = true;
        }
        if (report[i] == 0x20) {
            top1Held = true;
        }
        if (report[i] == 0x21) {
            top2Held = true;
        }
    }
    fnDown_ = fnHeld;
    UpdateTopButton(2, top1Held);
    UpdateTopButton(3, top2Held);
}

// The top buttons do nothing in Windows, so there is nothing to swallow: only press and release the mapping.
void InputBridge::UpdateTopButton(int button, bool held) {
    if (held == buttonHeld_[button]) {
        return;
    }
    buttonHeld_[button] = held;
    Action action = GetButtonAction(button);
    if (held) {
        PressCodes(action);
    } else {
        ReleaseCodes(action);
    }
}

LRESULT InputBridge::OnKey(int code, WPARAM wParam, LPARAM lParam) {
    if (code < 0) {
        return CallNextHookEx(keyHook_, code, wParam, lParam);
    }
    const KBDLLHOOKSTRUCT* key = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
    int vk = static_cast<int>(key->vkCode);
    bool injected = (key->flags & LLKHF_INJECTED) != 0;
    // [ZeroLabs] 2026-12-21 8:45 PM - added: last real input, for fast wake detection
    if (!injected) {
        lastInputTick_.store(GetTickCount64(), std::memory_order_relaxed);
    }
    bool keyDown = wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN;

    if (enabled && !injected) {
        int mediaKey = MediaKeyFor(vk);
        bool isFnKey = mediaKey >= 0 || vk == kF11 || vk == kF12;
        if (keyDown && fnDown_ && isFnKey) {
            swallowedKeys_.insert(vk);
            if (vk == kF11) {
                pendingBrightnessSteps_--;
            } else if (vk == kF12) {
                pendingBrightnessSteps_++;
            } else if (mediaKey != 0) {
                TapKey(mediaKey);
            }
            return 1;
        }
        // The release of a swallowed key is swallowed too, even if Fn was released first.
        if (!keyDown && swallowedKeys_.erase(vk) > 0) {
            return 1;
        }
    }

    // Key remaps work in any keyboard mode. The first press presses the new key or keys; a held key repeats only the
    // last new key (Windows key repeat); the release releases them.
    Action remap;
    if (!injected && GetKeyRemap(vk, remap) && remap.kind != kKindDefault) {
        if (keyDown) {
            bool repeat = remappedHeld_.count(vk) > 0;
            remappedHeld_.insert(vk);
            if (!repeat) {
                PressCodes(remap);
            } else if (remap.kind == kKindKeys && !remap.codes.empty()) {
                SendKey(remap.codes.back(), false);
            }
        } else {
            remappedHeld_.erase(vk);
            ReleaseCodes(remap);
        }
        return 1;
    }
    return CallNextHookEx(keyHook_, code, wParam, lParam);
}

// Side buttons: XBUTTON1 (mouseData high word 1) = side 2, XBUTTON2 (2) = side 1. A mapped or disabled button is
// swallowed; Default passes it through.
LRESULT InputBridge::OnMouse(int code, WPARAM wParam, LPARAM lParam) {
    // [ZeroLabs] 2026-12-21 8:45 PM - added: last real input, for fast wake detection
    // One relaxed store per event: cheap enough for a 1000 Hz mouse, so the cursor never waits on it.
    if (code >= 0) {
        const MSLLHOOKSTRUCT* event = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
        if ((event->flags & LLMHF_INJECTED) == 0) {
            lastInputTick_.store(GetTickCount64(), std::memory_order_relaxed);
        }
    }
    bool xMessage = wParam == WM_XBUTTONDOWN || wParam == WM_XBUTTONUP;
    if (code >= 0 && xMessage) {
        const MSLLHOOKSTRUCT* mouse = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
        bool injected = (mouse->flags & LLMHF_INJECTED) != 0;
        int xButton = HIWORD(mouse->mouseData);
        int button = -1;
        if (xButton == XBUTTON2) {
            button = 0;
        }
        if (xButton == XBUTTON1) {
            button = 1;
        }
        if (!injected && button >= 0) {
            Action action = GetButtonAction(button);
            if (action.kind != kKindDefault) {
                if (wParam == WM_XBUTTONDOWN) {
                    PressCodes(action);
                } else {
                    ReleaseCodes(action);
                }
                return 1;
            }
        }
    }
    return CallNextHookEx(mouseHook_, code, wParam, lParam);
}

// A mapped button holds its key or mouse button as long as the physical button is held.
void InputBridge::PressCodes(const Action& action) {
    if (action.kind == kKindKeys) {
        for (int vk : action.codes) {
            SendKey(vk, false);
        }
    } else if (action.kind == kKindMouse && !action.codes.empty()) {
        SendMouseButton(action.codes[0], false);
    }
}

void InputBridge::ReleaseCodes(const Action& action) {
    if (action.kind == kKindKeys) {
        for (auto it = action.codes.rbegin(); it != action.codes.rend(); ++it) {
            SendKey(*it, true);
        }
    } else if (action.kind == kKindMouse && !action.codes.empty()) {
        SendMouseButton(action.codes[0], true);
    }
}

void InputBridge::SendKey(int vk, bool release) {
    INPUT input = {};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = static_cast<WORD>(vk);
    if (IsExtendedKey(vk)) {
        input.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    }
    if (release) {
        input.ki.dwFlags |= KEYEVENTF_KEYUP;
    }
    SendInput(1, &input, sizeof(INPUT));
}

void InputBridge::TapKey(int vk) {
    SendKey(vk, false);
    SendKey(vk, true);
}

// 1 left, 2 right, 3 middle, 4 back (XBUTTON1), 5 forward (XBUTTON2).
void InputBridge::SendMouseButton(int button, bool release) {
    INPUT input = {};
    input.type = INPUT_MOUSE;
    DWORD down = 0;
    DWORD up = 0;
    if (button == 1) {
        down = MOUSEEVENTF_LEFTDOWN;
        up = MOUSEEVENTF_LEFTUP;
    } else if (button == 2) {
        down = MOUSEEVENTF_RIGHTDOWN;
        up = MOUSEEVENTF_RIGHTUP;
    } else if (button == 3) {
        down = MOUSEEVENTF_MIDDLEDOWN;
        up = MOUSEEVENTF_MIDDLEUP;
    } else if (button == 4 || button == 5) {
        down = MOUSEEVENTF_XDOWN;
        up = MOUSEEVENTF_XUP;
        input.mi.mouseData = button == 4 ? XBUTTON1 : XBUTTON2;
    } else {
        return;
    }
    input.mi.dwFlags = release ? up : down;
    SendInput(1, &input, sizeof(INPUT));
}
