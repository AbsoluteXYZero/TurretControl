// [ZeroLabs] 2026-11-26 - Input bridge: raw input for the Fn/top-button report, low-level keyboard and mouse hooks,
// and SendInput. It runs on its own thread with its own message loop, so the mouse hook never stutters while another
// thread waits for a HID exchange. Port of the PowerShell version's InputBridge.
//
// In driver mode the keyboard sends no Fn media keys and no Xbox key. Fn then arrives as report 04 with byte 01 on
// MI_01 Col04, and the mouse top buttons as bytes 20 and 21 on the same report. The bytes are key codes, not bits.
#pragma once
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

class InputBridge {
public:
    // Mouse buttons: 0 = side 1 (front, XBUTTON2), 1 = side 2 (rear, XBUTTON1), 2 = top 1 (code 20), 3 = top 2 (21).
    static constexpr int kKindDefault = 0;
    static constexpr int kKindDisabled = 1;
    static constexpr int kKindKeys = 2;     // codes = virtual keys, modifiers first
    static constexpr int kKindMouse = 3;    // codes[0] = 1 left, 2 right, 3 middle, 4 back, 5 forward

    struct Action {
        int kind = kKindDefault;
        std::vector<int> codes;
    };

    InputBridge();
    ~InputBridge();

    void SetButtonAction(int button, const Action& action);
    void ClearKeyRemaps();
    void AddKeyRemap(int fromKey, const Action& action);

    // Brightness steps from Fn+F11 (-1) and Fn+F12 (+1) since the last call.
    int TakeBrightnessSteps() { return pendingBrightnessSteps_.exchange(0); }

    // True while the keyboard is in driver mode, so Fn+F-keys must be translated here.
    std::atomic<bool> enabled{false};

    static int NormalizeKey(int vk);

    // [ZeroLabs] 2026-12-21 8:45 PM - added: last real input, for fast wake detection
    // GetTickCount64 of the last key or mouse event that a person made (any keyboard or mouse: the hooks do not say
    // which device). The device thread uses it to check a sleeping Turret device at once.
    uint64_t LastInputTick() const { return lastInputTick_.load(std::memory_order_relaxed); }

private:
    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK KeyHook(int code, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK MouseHook(int code, WPARAM wParam, LPARAM lParam);

    void Run();
    void OnRawInput(HRAWINPUT rawInput);
    bool IsBridgeDevice(HANDLE device);
    void UpdateTopButton(int button, bool held);
    LRESULT OnKey(int code, WPARAM wParam, LPARAM lParam);
    LRESULT OnMouse(int code, WPARAM wParam, LPARAM lParam);
    Action GetButtonAction(int button);
    bool GetKeyRemap(int vk, Action& action);

    static void PressCodes(const Action& action);
    static void ReleaseCodes(const Action& action);
    static void SendKey(int vk, bool release);
    static void TapKey(int vk);
    static void SendMouseButton(int button, bool release);

    static InputBridge* instance_;

    std::mutex sync_;
    Action buttons_[4];
    bool buttonHeld_[4] = {};
    std::map<int, Action> keyRemaps_;
    std::set<int> remappedHeld_;
    std::map<HANDLE, bool> bridgeDevices_;
    std::set<int> swallowedKeys_;
    std::atomic<bool> fnDown_{false};
    std::atomic<int> pendingBrightnessSteps_{0};
    std::atomic<uint64_t> lastInputTick_{0};

    std::thread thread_;
    DWORD threadId_ = 0;
    HWND window_ = nullptr;
    HHOOK keyHook_ = nullptr;
    HHOOK mouseHook_ = nullptr;
};
