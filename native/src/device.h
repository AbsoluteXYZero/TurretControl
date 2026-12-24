// [ZeroLabs] 2026-11-26 - The device worker: one thread that owns every command to the Turret, so the window never
// waits for the hardware. It runs the PowerShell version's timers (status 60 s, charging 10 s, brightness keys 150 ms,
// low-battery blink 250 ms, blink recheck 1 s, settle 5 s, auto resync) and the actions the window asks for.
#pragma once
#include "input_bridge.h"
#include "settings.h"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

class TurretHid;
class SpectrumEngine;

// The battery state of one device, as the tray icon shows it.
struct BatteryIcon {
    enum Status { kOk, kCharging, kAsleep, kMissing };
    Status status = kMissing;
    int percent = 0;
};

// What the window shows from the device thread.
struct DeviceView {
    std::string keyboardText = "unknown";
    std::string mouseText = "unknown";
    // [ZeroLabs] 2026-12-23 4:14 PM - added: battery states for the colors in the Battery section
    BatteryIcon keyboardIcon;
    BatteryIcon mouseIcon;
    // [ZeroLabs] 2026-12-23 3:40 PM - edited: a result per device, for the check marks beside the timeouts
    // sleepResultId counts the sends; each Saved flag says whether that device answered the last one.
    int sleepResultId = 0;
    bool keyboardSleepSaved = false;
    bool mouseSleepSaved = false;
};

// Action text, as saved in the settings: 'default', 'disabled', 'mouse:N', 'keys:VK,VK,...'.
InputBridge::Action ParseAction(const std::string& text);

class Device {
public:
    Device(SettingsStore& settings, TurretHid& hid, SpectrumEngine& spectrum, InputBridge& bridge);
    ~Device();

    void Start();
    // Stops the timers and puts the keyboard back in normal mode (driver mode without the app leaves no media keys).
    void Stop();

    // Runs a task on the device thread.
    void Post(std::function<void()> task);

    // Tasks for the window and the tray menu. Each one runs on the device thread.
    void RequestLighting();                 // brightness and lighting
    void RequestResync();                   // lighting only (effect, colors, speeds; the tray menu's resync)
    void RequestSleepTimeouts();            // with a result line for the window
    // [ZeroLabs] 2026-12-23 2:42 PM - added: keep both awake
    // Puts the user's sleep timeouts back before the PC sleeps. Waits up to 2 s for the device thread.
    void RestoreTimeoutsNow();
    void RequestDpi();
    void RequestPollRate();
    void RequestKeyboardMode();
    void RequestButtons();                  // button and key remaps, and the keyboard mode they need
    void RequestAutoResyncTimer();
    void RequestReconnect();

    DeviceView View();
    void ClearSleepResult();

    std::function<void(const BatteryIcon& keyboard, const BatteryIcon& mouse)> onIcons;
    // Level: 0 information, 1 warning, 2 error.
    std::function<void(const std::string& text, int level)> onBalloon;

private:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;

    struct Battery {
        bool present = false;
        int percent = 0;
        bool charging = false;
    };

    void Run();
    TimePoint NextDeadline() const;
    void RunDueTimers();

    bool Send(bool keyboard, uint8_t commandClass, uint8_t commandId, uint8_t size, const std::vector<uint8_t>& args);
    void SetLighting();
    void SetBrightness();
    void SetSleepTimeout(bool keyboard, int seconds);
    // [ZeroLabs] 2026-12-23 2:42 PM - added: keep both awake
    void ManageKeepAwake();
    void RestoreUserTimeouts();
    void SetAllSettings();
    void SetMousePollRate();
    void SetMouseDpi();
    uint8_t WantedKeyboardMode();
    void SetKeyboardMode();
    void SetButtonMappings();
    void TestKeyboardMode();
    void ApplyBrightnessKeys();
    Battery GetBattery(bool keyboard);
    void UpdateStatus();
    void TestChargingChange();
    // [ZeroLabs] 2026-12-21 8:45 PM - added: fast wake detection
    void ProbeWake();
    void MarkAsleep(bool keyboard);
    void MouseWarningStep();
    void MouseRecheck();
    void StartMouseWarning();
    void StopMouseWarning();
    void StartSettleApply();
    // [ZeroLabs] 2026-12-24 2:38 AM - added: a low reading right after a wake is checked again
    bool DoubtLowReading(Battery& battery, TimePoint wokeAt, bool& rechecked, int lastPercent, const char* name);
    void UpdateAutoResyncTimer();
    void UpdateLowBatteryAlert(const char* label, const Battery& battery, int& alertLevel);
    void ShowStatus(BatteryIcon keyboard, BatteryIcon mouse);
    void SetTexts(const std::string& keyboard, const std::string& mouse);

    SettingsStore& store_;
    TurretHid& hid_;
    SpectrumEngine& spectrum_;
    InputBridge& bridge_;

    std::thread thread_;
    std::mutex queueLock_;
    std::condition_variable queueSignal_;
    std::deque<std::function<void()>> queue_;
    bool stopping_ = false;

    std::mutex viewLock_;
    DeviceView view_;

    // Device thread only.
    TimePoint statusAt_ = TimePoint::max();
    TimePoint chargingAt_ = TimePoint::max();
    TimePoint brightnessKeysAt_ = TimePoint::max();
    TimePoint warningAt_ = TimePoint::max();
    TimePoint recheckAt_ = TimePoint::max();
    TimePoint settleAt_ = TimePoint::max();
    TimePoint resyncAt_ = TimePoint::max();
    // [ZeroLabs] 2026-12-21 8:45 PM - added: fast wake detection
    TimePoint wakeProbeAt_ = TimePoint::max();
    // [ZeroLabs] 2026-12-23 2:42 PM - added: keep both awake
    // True while that device holds the long timeout (as far as the app knows).
    TimePoint keepAwakeAt_ = TimePoint::max();
    bool keyboardLong_ = false;
    // [ZeroLabs] 2026-12-24 2:38 AM - added: a low reading right after a wake is checked again
    TimePoint keyboardWokeAt_ = {};
    TimePoint mouseWokeAt_ = {};
    bool keyboardRechecked_ = false;
    bool mouseRechecked_ = false;
    int lastKeyboardPercent_ = -1;
    int lastMousePercent_ = -1;
    bool mouseLong_ = false;
    TimePoint lastWakeProbe_ = {};
    uint64_t probedInputTick_ = 0;

    // Awake and charging: -1 = not read yet, 0 = no, 1 = yes.
    int keyboardAwake_ = -1;
    int mouseAwake_ = -1;
    int keyboardCharging_ = -1;
    int mouseCharging_ = -1;
    int keyboardAlertLevel_ = 0;
    int mouseAlertLevel_ = 0;
    bool synapseWarned_ = false;

    bool mouseWarningActive_ = false;
    bool mouseWarningOn_ = false;
    bool mouseWarningPaused_ = false;
    int mouseRecheckCount_ = 0;
};
