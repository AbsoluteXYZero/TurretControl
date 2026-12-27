// [ZeroLabs] 2026-11-26 - Device worker. Each function is a port of the PowerShell function with the same name
// (Set-Lighting -> SetLighting, Update-Status -> UpdateStatus, ...), with the same comments on why.
#include "device.h"
#include "hid.h"
#include "log.h"
#include "spectrum.h"

#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <future>
#include <memory>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace {

constexpr uint8_t kNoStore = 0x00;
constexpr uint8_t kVarStore = 0x01;
constexpr uint8_t kZeroLed = 0x00;

// Battery color levels: white above 15%, warning from 6% to 15%, danger at 5% or less.
constexpr int kWarningPercent = 15;
constexpr int kDangerPercent = 5;

constexpr int kMinDpi = 100;
constexpr int kMaxDpi = 16000;

// The low-battery blink runs at 75% brightness.
constexpr uint8_t kMouseWarningBrightness = 191;

struct Rgb {
    uint8_t red = 0;
    uint8_t green = 0;
    uint8_t blue = 0;
};

Rgb ParseHex(const std::string& hex) {
    Rgb color;
    if (hex.size() != 6) {
        return color;
    }
    try {
        color.red = static_cast<uint8_t>(std::stoi(hex.substr(0, 2), nullptr, 16));
        color.green = static_cast<uint8_t>(std::stoi(hex.substr(2, 2), nullptr, 16));
        color.blue = static_cast<uint8_t>(std::stoi(hex.substr(4, 2), nullptr, 16));
    } catch (...) {
        return Rgb();
    }
    return color;
}

// Scales a color to the brightness setting (0-255), for the mouse.
Rgb Scaled(Rgb color, int brightness) {
    double scale = brightness / 255.0;
    color.red = static_cast<uint8_t>(std::lround(color.red * scale));
    color.green = static_cast<uint8_t>(std::lround(color.green * scale));
    color.blue = static_cast<uint8_t>(std::lround(color.blue * scale));
    return color;
}

struct Request {
    uint8_t size = 0;
    std::vector<uint8_t> args;
};

void AddColor(std::vector<uint8_t>& args, Rgb color) {
    args.push_back(color.red);
    args.push_back(color.green);
    args.push_back(color.blue);
}

// The extended matrix effect request (0x0F 0x02): [storage, led, effect, ...].
Request EffectRequest(const Settings& settings, std::string effect, bool keyboard) {
    Rgb color1 = ParseHex(settings.color1);
    Rgb color2 = ParseHex(settings.color2);
    uint8_t speed = static_cast<uint8_t>(std::clamp(settings.effectSpeed, 1, 3));

    // The mouse colors carry the brightness (its brightness command is set to 100%, because the mouse ignores it in
    // some states). Effects without a color (random breathing) cannot be scaled.
    if (!keyboard) {
        color1 = Scaled(color1, settings.brightness);
        color2 = Scaled(color2, settings.brightness);
        // The mouse has no wave or starlight effect. Give it the nearest effect it has.
        if (effect == "wave") {
            effect = "spectrum";
        }
        if (effect == "starlight") {
            effect = "breath-single";
        }
    }

    Request request;
    if (effect == "off") {
        request.size = 0x06;
        request.args = {kNoStore, kZeroLed, 0x00};
    } else if (effect == "static") {
        request.size = 0x09;
        request.args = {kNoStore, kZeroLed, 0x01, 0x00, 0x00, 0x01};
        AddColor(request.args, color1);
    } else if (effect == "breath-single") {
        request.size = 0x09;
        request.args = {kNoStore, kZeroLed, 0x02, 0x01, 0x00, 0x01};
        AddColor(request.args, color1);
    } else if (effect == "breath-dual") {
        request.size = 0x0C;
        request.args = {kNoStore, kZeroLed, 0x02, 0x02, 0x00, 0x02};
        AddColor(request.args, color1);
        AddColor(request.args, color2);
    } else if (effect == "breath-random") {
        request.size = 0x06;
        request.args = {kNoStore, kZeroLed, 0x02};
    } else if (effect == "reactive") {
        request.size = 0x09;
        request.args = {kNoStore, kZeroLed, 0x05, 0x00, speed, 0x01};
        AddColor(request.args, color1);
    } else if (effect == "wave") {
        // 0x28 is the normal wave speed. Lower values are faster.
        uint8_t direction = static_cast<uint8_t>(settings.waveDirection);
        request.size = 0x06;
        request.args = {kNoStore, kZeroLed, 0x04, direction, 0x28};
    } else if (effect == "starlight") {
        request.size = 0x09;
        request.args = {kNoStore, kZeroLed, 0x07, 0x00, speed, 0x01};
        AddColor(request.args, color1);
    } else {
        request.size = 0x06;
        request.args = {kNoStore, kZeroLed, 0x03};
    }
    return request;
}

// Only the Synapse app (Synapse 3 or the Synapse 4 app engine). The background services run all the time and do not
// overwrite settings.
bool SynapseRunning() {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return false;
    }
    bool found = false;
    PROCESSENTRY32W entry = {};
    entry.dwSize = sizeof entry;
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
        bool synapse3 = _wcsicmp(entry.szExeFile, L"Razer Synapse 3.exe") == 0;
        bool appEngine = _wcsicmp(entry.szExeFile, L"RazerAppEngine.exe") == 0;
        if (synapse3 || appEngine) {
            found = true;
            break;
        }
    }
    CloseHandle(snapshot);
    return found;
}

std::string FormatBattery(bool present, int percent, bool charging) {
    if (!present) {
        return "asleep or off";
    }
    std::string text = std::to_string(percent) + "%";
    if (charging) {
        text += ", charging";
    }
    return text;
}

}  // namespace

InputBridge::Action ParseAction(const std::string& text) {
    InputBridge::Action action;
    try {
        if (text == "disabled") {
            action.kind = InputBridge::kKindDisabled;
        } else if (text.rfind("mouse:", 0) == 0) {
            action.kind = InputBridge::kKindMouse;
            action.codes.push_back(std::stoi(text.substr(6)));
        } else if (text.rfind("keys:", 0) == 0) {
            std::stringstream list(text.substr(5));
            std::string code;
            while (std::getline(list, code, ',')) {
                action.codes.push_back(std::stoi(code));
            }
            action.kind = InputBridge::kKindKeys;
        }
    } catch (...) {
        WriteLog("Cannot read the button action '" + text + "'. Default used.");
        return InputBridge::Action();
    }
    return action;
}

Device::Device(SettingsStore& settings, TurretHid& hid, SpectrumEngine& spectrum, InputBridge& bridge)
    : store_(settings), hid_(hid), spectrum_(spectrum), bridge_(bridge) {}

Device::~Device() {
    Stop();
}

void Device::Start() {
    thread_ = std::thread(&Device::Run, this);
}

void Device::Stop() {
    if (!thread_.joinable()) {
        return;
    }
    {
        std::lock_guard<std::mutex> guard(queueLock_);
        stopping_ = true;
    }
    queueSignal_.notify_one();
    thread_.join();
}

void Device::Post(std::function<void()> task) {
    {
        std::lock_guard<std::mutex> guard(queueLock_);
        queue_.push_back(std::move(task));
    }
    queueSignal_.notify_one();
}

DeviceView Device::View() {
    std::lock_guard<std::mutex> guard(viewLock_);
    return view_;
}

void Device::ClearSleepResult() {
}

void Device::RequestLighting() {
    Post([this] {
        SetBrightness();
        SetLighting();
    });
}

void Device::RequestResync() {
    Post([this] { SetLighting(); });
}

void Device::RequestSleepTimeouts() {
    Post([this] {
        Settings settings = store_.Get();
        SetSleepTimeout(true, settings.keyboardTimeout);
        bool keyboardOk = TurretHid::LastStatus() == TurretHid::kStatusSuccess;
        SetSleepTimeout(false, settings.mouseTimeout);
        bool mouseOk = TurretHid::LastStatus() == TurretHid::kStatusSuccess;
        // [ZeroLabs] 2026-12-23 2:42 PM - added: keep both awake
        keyboardLong_ = false;
        mouseLong_ = false;

        // [ZeroLabs] 2026-12-23 3:40 PM - edited: a result per device, for the check marks beside the timeouts
        // A device that did not answer gets the saved value at its next wake (SetAllSettings).
        std::lock_guard<std::mutex> guard(viewLock_);
        view_.sleepResultId++;
        view_.keyboardSleepSaved = keyboardOk;
        view_.mouseSleepSaved = mouseOk;
    });
}

void Device::RequestDpi() {
    Post([this] { SetMouseDpi(); });
}

void Device::RequestPollRate() {
    Post([this] { SetMousePollRate(); });
}

void Device::RequestKeyboardMode() {
    Post([this] { SetKeyboardMode(); });
}

void Device::RequestButtons() {
    Post([this] {
        SetButtonMappings();
        SetKeyboardMode();
    });
}

void Device::RequestAutoResyncTimer() {
    Post([this] { UpdateAutoResyncTimer(); });
}

void Device::RequestReconnect() {
    Post([this] {
        hid_.Close();
        UpdateStatus();
    });
}

// ---------------------------------------------------------------------------------------------------------------
// The thread and its timers.

void Device::Run() {
    // The remaps are software, so they apply at start even before the receiver answers.
    SetButtonMappings();
    if (hid_.Connect()) {
        SetAllSettings();
        StartSettleApply();
    }
    UpdateStatus();
    UpdateAutoResyncTimer();

    TimePoint now = Clock::now();
    statusAt_ = now + std::chrono::seconds(60);
    chargingAt_ = now + std::chrono::seconds(10);
    brightnessKeysAt_ = now + std::chrono::milliseconds(150);
    wakeProbeAt_ = now + std::chrono::seconds(1);
    keepAwakeAt_ = now + std::chrono::seconds(5);

    while (true) {
        std::deque<std::function<void()>> tasks;
        {
            std::unique_lock<std::mutex> lock(queueLock_);
            auto ready = [this] { return !queue_.empty() || stopping_; };
            TimePoint next = NextDeadline();
            if (next == TimePoint::max()) {
                queueSignal_.wait(lock, ready);
            } else {
                queueSignal_.wait_until(lock, next, ready);
            }
            if (stopping_) {
                break;
            }
            tasks.swap(queue_);
        }
        for (auto& task : tasks) {
            task();
        }
        RunDueTimers();
    }

    // [ZeroLabs] 2026-12-23 2:42 PM - added: keep both awake
    // Exit: the user's timeouts go back first, or the devices would keep the long timeout without the app.
    RestoreUserTimeouts();

    // Exit: back to normal mode. Without the app, driver mode leaves no media keys.
    spectrum_.Stop();
    bridge_.enabled = false;
    if (WantedKeyboardMode() == 0x03) {
        hid_.Exchange(true, 0x00, 0x04, 0x02, {0x00, 0x00});
    }
    hid_.Close();
}

Device::TimePoint Device::NextDeadline() const {
    TimePoint next = statusAt_;
    for (TimePoint at : {chargingAt_, brightnessKeysAt_, warningAt_, recheckAt_, settleAt_, resyncAt_, wakeProbeAt_, keepAwakeAt_}) {
        next = std::min(next, at);
    }
    return next;
}

void Device::RunDueTimers() {
    TimePoint now = Clock::now();

    if (now >= brightnessKeysAt_) {
        brightnessKeysAt_ = now + std::chrono::milliseconds(150);
        ApplyBrightnessKeys();
    }
    if (now >= warningAt_) {
        // Each send takes about 50 ms, so one on or off step is about 300 ms.
        warningAt_ = now + std::chrono::milliseconds(250);
        MouseWarningStep();
    }
    if (now >= recheckAt_) {
        recheckAt_ = now + std::chrono::seconds(1);
        MouseRecheck();
    }
    if (now >= settleAt_) {
        settleAt_ = TimePoint::max();
        SetBrightness();
        SetLighting();
    }
    // [ZeroLabs] 2026-12-21 8:45 PM - added: fast wake detection
    if (now >= wakeProbeAt_) {
        wakeProbeAt_ = now + std::chrono::seconds(1);
        ProbeWake();
    }
    // [ZeroLabs] 2026-12-23 2:42 PM - added: keep both awake
    if (now >= keepAwakeAt_) {
        keepAwakeAt_ = now + std::chrono::seconds(5);
        ManageKeepAwake();
    }
    if (now >= chargingAt_) {
        chargingAt_ = now + std::chrono::seconds(10);
        TestChargingChange();
    }
    if (now >= statusAt_) {
        statusAt_ = now + std::chrono::seconds(60);
        UpdateStatus();
    }
    if (now >= resyncAt_) {
        int minutes = store_.Get().autoResyncMinutes;
        resyncAt_ = now + std::chrono::minutes(std::max(1, minutes));
        // Skip while both devices sleep: the commands fail, and they filled the log overnight.
        bool bothAsleep = keyboardAwake_ == 0 && mouseAwake_ == 0;
        if (!bothAsleep) {
            SetLighting();
        }
    }
}

// Settle apply: brightness and lighting sent a second time, 5 seconds after a connect or a wake. A device can restore
// its own stored settings shortly after it wakes, which overwrites the first send.
// [ZeroLabs] 2026-12-24 2:38 AM - added: a low reading right after a wake is checked again
// The mouse's first battery reading after a long sleep can be 0-5% and correct itself seconds later: it started the
// low-battery alert and the red blink at 0% on 2026-12-24, and the level was 33% a few seconds later. So for 30 s
// after a wake, a reading of 5% or less (not charging) is not trusted until a second reading 3 s later agrees. The
// widget shows the last known level meanwhile. Returns true while the reading is in doubt.
bool Device::DoubtLowReading(Battery& battery, TimePoint wokeAt, bool& rechecked, int lastPercent, const char* name) {
    TimePoint now = Clock::now();
    bool recentWake = wokeAt != TimePoint{} && now - wokeAt < std::chrono::seconds(30);
    bool low = battery.present && !battery.charging && battery.percent <= kDangerPercent;
    if (!low || !recentWake) {
        rechecked = false;
        return false;
    }
    if (rechecked) {
        // The second reading is also low: it is real.
        rechecked = false;
        return false;
    }
    rechecked = true;
    statusAt_ = std::min(statusAt_, now + std::chrono::seconds(3));
    WriteLog(std::string(name) + " reported " + std::to_string(battery.percent) +
             "% right after waking. Checking again in 3 s.");
    if (lastPercent > kDangerPercent) {
        battery.percent = lastPercent;
    }
    return true;
}

void Device::StartSettleApply() {
    settleAt_ = Clock::now() + std::chrono::seconds(5);
}

void Device::UpdateAutoResyncTimer() {
    int minutes = store_.Get().autoResyncMinutes;
    if (minutes > 0) {
        resyncAt_ = Clock::now() + std::chrono::minutes(minutes);
    } else {
        resyncAt_ = TimePoint::max();
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Commands.

bool Device::Send(bool keyboard, uint8_t commandClass, uint8_t commandId, uint8_t size,
                  const std::vector<uint8_t>& args) {
    if (hid_.Exchange(keyboard, commandClass, commandId, size, args)) {
        return true;
    }
    char line[96];
    std::snprintf(line, sizeof line, "Command %02X:%02X to %s failed, status 0x%02X", commandClass, commandId,
                  keyboard ? "keyboard" : "mouse", TurretHid::LastStatus());
    WriteLog(line);
    return false;
}

// Lighting: Spectrum is drawn by the SpectrumEngine thread for both devices. Wave keeps the keyboard's built-in wave
// and gives the mouse the drawn Spectrum. Every other effect is the devices' built-in effect, with the mouse colors
// scaled to the brightness. The mouse is skipped while its low-battery warning blinks.
void Device::SetLighting() {
    Settings settings = store_.Get();
    const std::string& effect = settings.effect;
    bool engineKeyboard = effect == "spectrum";
    bool engineMouse = (effect == "spectrum" || effect == "wave") && !mouseWarningActive_;

    // Hand devices back from the engine first, so it cannot overwrite a built-in effect sent below.
    if (!engineKeyboard) {
        spectrum_.keyboardEnabled = false;
    }
    if (!engineMouse) {
        spectrum_.mouseEnabled = false;
    }
    if (!engineKeyboard && !engineMouse) {
        spectrum_.Stop();
    }

    if (!engineKeyboard) {
        Request request = EffectRequest(settings, effect, true);
        Send(true, 0x0F, 0x02, request.size, request.args);
    }
    if (!engineMouse && !mouseWarningActive_) {
        Request request = EffectRequest(settings, effect, false);
        Send(false, 0x0F, 0x02, request.size, request.args);
    }

    spectrum_.mouseScale = settings.brightness / 255.0;
    spectrum_.cycleSeconds = std::max(1, settings.spectrumCycleSeconds);
    spectrum_.keyboardEnabled = engineKeyboard;
    spectrum_.mouseEnabled = engineMouse;
    if (engineKeyboard || engineMouse) {
        spectrum_.Start();
    }
}

// Keyboard: the brightness setting. Mouse: always 100%, because its colors carry the brightness (it ignores the
// brightness command in some states).
void Device::SetBrightness() {
    uint8_t brightness = static_cast<uint8_t>(std::clamp(store_.Get().brightness, 0, 255));
    Send(true, 0x0F, 0x04, 0x03, {kVarStore, kZeroLed, brightness});
    if (!mouseWarningActive_) {
        Send(false, 0x0F, 0x04, 0x03, {kVarStore, kZeroLed, 0xFF});
    }
}

// Sleep timeout: SET 0x07 0x03, 2 bytes, big-endian seconds. The device keeps it after a power cycle.
void Device::SetSleepTimeout(bool keyboard, int seconds) {
    seconds = std::clamp(seconds, 60, 65535);
    uint8_t high = static_cast<uint8_t>((seconds >> 8) & 0xFF);
    uint8_t low = static_cast<uint8_t>(seconds & 0xFF);
    Send(keyboard, 0x07, 0x03, 0x02, {high, low});
}

void Device::SetAllSettings() {
    if (!hid_.IsOpen()) {
        return;
    }
    // [ZeroLabs] 2026-12-23 2:29 PM - added: log each burst of settings
    WriteLog("Sending all settings (sleep timeouts, buttons, keyboard mode, DPI, polling rate, brightness, lighting).");
    Settings settings = store_.Get();
    SetSleepTimeout(true, settings.keyboardTimeout);
    SetSleepTimeout(false, settings.mouseTimeout);
    // [ZeroLabs] 2026-12-23 2:42 PM - added: keep both awake
    // The user's timeouts were just sent; ManageKeepAwake raises them again within 5 s if there is input.
    keyboardLong_ = false;
    mouseLong_ = false;
    SetButtonMappings();
    SetKeyboardMode();
    SetMouseDpi();
    SetMousePollRate();
    SetBrightness();
    SetLighting();
}

// Polling rate: SET 0x00 0x0E, size 2, [0x01, code]. The Turret uses the newer Razer code table (0x08 = 1000 Hz,
// 0x10 = 500 Hz), not OpenRazer's 0x01/0x02. Tested 2026-10-17.
void Device::SetMousePollRate() {
    uint8_t code = 0x08;
    if (store_.Get().mousePollRate == 500) {
        code = 0x10;
    }
    Send(false, 0x00, 0x0E, 0x02, {0x01, code});
}

// Mouse DPI: SET 0x04 0x05, size 7, [VARSTORE, X high, X low, Y high, Y low, 0, 0], as in OpenRazer. X and Y get the
// same value.
void Device::SetMouseDpi() {
    int dpi = std::clamp(store_.Get().mouseDpi, kMinDpi, kMaxDpi);
    uint8_t high = static_cast<uint8_t>((dpi >> 8) & 0xFF);
    uint8_t low = static_cast<uint8_t>(dpi & 0xFF);
    Send(false, 0x04, 0x05, 0x07, {kVarStore, high, low, high, low, 0x00, 0x00});
}

// Keyboard device mode: SET 0x00 0x04 [mode, 0], GET 0x00 0x84. Mode 0x03 (driver mode) silences the Xbox key; the
// InputBridge then makes the Fn media keys. The mouse top buttons' codes were recorded in driver mode, so a mapped top
// button also needs driver mode.
uint8_t Device::WantedKeyboardMode() {
    Settings settings = store_.Get();
    bool topMapped = settings.buttonTop1 != "default" || settings.buttonTop2 != "default";
    if (settings.xboxKeyDisabled || topMapped) {
        return 0x03;
    }
    return 0x00;
}

void Device::SetKeyboardMode() {
    uint8_t mode = WantedKeyboardMode();
    Send(true, 0x00, 0x04, 0x02, {mode, 0x00});
    bridge_.enabled = mode == 0x03;
}

// Software remaps in the InputBridge: the four mouse buttons and the keyboard keys ("VK=action").
void Device::SetButtonMappings() {
    Settings settings = store_.Get();
    const std::string* buttons[4] = {&settings.buttonSide1, &settings.buttonSide2, &settings.buttonTop1,
                                     &settings.buttonTop2};
    for (int index = 0; index < 4; index++) {
        bridge_.SetButtonAction(index, ParseAction(*buttons[index]));
    }

    bridge_.ClearKeyRemaps();
    for (const std::string& remap : settings.keyRemaps) {
        size_t equals = remap.find('=');
        if (equals == std::string::npos) {
            continue;
        }
        try {
            int fromKey = std::stoi(remap.substr(0, equals));
            bridge_.AddKeyRemap(fromKey, ParseAction(remap.substr(equals + 1)));
        } catch (...) {
            WriteLog("Cannot read the key remap '" + remap + "'. Skipped.");
        }
    }
}

// Puts the keyboard back in driver mode if something (Synapse, a reconnect) switched it to normal.
void Device::TestKeyboardMode() {
    std::vector<uint8_t> reply;
    if (!hid_.Exchange(true, 0x00, 0x84, 0x02, {}, &reply)) {
        return;
    }
    uint8_t wanted = WantedKeyboardMode();
    if (reply[0] != wanted) {
        char line[80];
        std::snprintf(line, sizeof line, "Keyboard mode was 0x%02X, wanted 0x%02X. Set again.", reply[0], wanted);
        WriteLog(line);
        SetKeyboardMode();
    }
}

// Fn+F11 / Fn+F12: brightness down / up in steps of 5 percentage points.
void Device::ApplyBrightnessKeys() {
    int steps = bridge_.TakeBrightnessSteps();
    if (steps == 0) {
        return;
    }
    store_.Change([steps](Settings& settings) {
        int percent = static_cast<int>(std::lround(settings.brightness * 100.0 / 255.0));
        percent = std::clamp(percent + 5 * steps, 0, 100);
        settings.brightness = static_cast<int>(std::lround(percent * 255.0 / 100.0));
    });
    SetBrightness();
    SetLighting();
}

// Battery: GET 0x07 0x80, level 0-255 in argument 1. Charging: GET 0x07 0x84, argument 1.
Device::Battery Device::GetBattery(bool keyboard) {
    Battery battery;
    std::vector<uint8_t> reply;
    if (!hid_.Exchange(keyboard, 0x07, 0x80, 0x02, {}, &reply)) {
        return battery;
    }
    battery.present = true;
    battery.percent = static_cast<int>(std::lround(reply[1] * 100.0 / 255.0));

    std::vector<uint8_t> chargeReply;
    if (hid_.Exchange(keyboard, 0x07, 0x84, 0x02, {}, &chargeReply)) {
        battery.charging = chargeReply[1] == 1;
    }
    return battery;
}

void Device::SetTexts(const std::string& keyboard, const std::string& mouse) {
    std::lock_guard<std::mutex> guard(viewLock_);
    view_.keyboardText = keyboard;
    view_.mouseText = mouse;
}

void Device::ShowStatus(BatteryIcon keyboard, BatteryIcon mouse) {
    // [ZeroLabs] 2026-12-23 4:14 PM - added: battery states for the colors in the Battery section
    {
        std::lock_guard<std::mutex> guard(viewLock_);
        view_.keyboardIcon = keyboard;
        view_.mouseIcon = mouse;
    }
    if (onIcons) {
        onIcons(keyboard, mouse);
    }
}

// Alert level: 0 = none, 1 = warning shown, 2 = danger shown. Each level alerts one time per discharge.
void Device::UpdateLowBatteryAlert(const char* label, const Battery& battery, int& alertLevel) {
    if (!battery.present) {
        return;
    }
    int level = 0;
    if (battery.percent <= kDangerPercent) {
        level = 2;
    } else if (battery.percent <= kWarningPercent) {
        level = 1;
    }
    if (battery.charging) {
        level = 0;
    }

    if (level > alertLevel && onBalloon) {
        onBalloon(std::string(label) + " battery is low: " + std::to_string(battery.percent) + "%.", level);
    }

    // Reset after a charge, with a 5% margin so the alert does not repeat at the edge.
    if (battery.percent > kWarningPercent + 5 || battery.charging) {
        alertLevel = 0;
    } else if (level > alertLevel) {
        alertLevel = level;
    }
}

void Device::UpdateStatus() {
    if (SynapseRunning()) {
        if (!synapseWarned_ && onBalloon) {
            onBalloon("Synapse is running. It overwrites the lighting and the sleep timeout.", 1);
        }
        synapseWarned_ = true;
    } else {
        synapseWarned_ = false;
    }

    BatteryIcon missing;
    missing.status = BatteryIcon::kMissing;

    // Reconnect after the receiver was unplugged. A new connection gets all settings again.
    if (!hid_.IsOpen()) {
        if (!hid_.Connect()) {
            SetTexts("receiver not found", "receiver not found");
            ShowStatus(missing, missing);
            return;
        }
        SetAllSettings();
        StartSettleApply();
    }

    Battery keyboardBattery = GetBattery(true);

    // Receiver lost: close the handle. The next status check reconnects.
    if (!keyboardBattery.present && TurretHid::LastStatus() == TurretHid::kStatusTransportError) {
        WriteLog("Receiver lost.");
        hid_.Close();
        SetTexts("receiver lost, retrying", "receiver lost, retrying");
        ShowStatus(missing, missing);
        return;
    }
    Battery mouseBattery = GetBattery(false);

    bool keyboardAwake = keyboardBattery.present;
    bool mouseAwake = mouseBattery.present;

    // A device that wakes up starts its effect from its own point, so it is out of phase. A wake gets ALL settings:
    // after a PC restart the commands sent at start fail (devices asleep).
    bool keyboardWoke = keyboardAwake_ == 0 && keyboardAwake;
    bool mouseWoke = mouseAwake_ == 0 && mouseAwake;
    if (keyboardWoke || mouseWoke) {
        // [ZeroLabs] 2026-12-23 2:29 PM - edited: names the device that woke
        std::string woke = keyboardWoke && mouseWoke ? "Both devices" : (keyboardWoke ? "The keyboard" : "The mouse");
        WriteLog(woke + " woke up. Applying all settings.");
        SetAllSettings();
        StartSettleApply();
    }

    // [ZeroLabs] 2026-12-24 2:38 AM - added: a low reading right after a wake is checked again
    TimePoint checkedAt = Clock::now();
    if (keyboardWoke) {
        keyboardWokeAt_ = checkedAt;
    }
    if (mouseWoke) {
        mouseWokeAt_ = checkedAt;
    }
    bool keyboardDoubtful =
        DoubtLowReading(keyboardBattery, keyboardWokeAt_, keyboardRechecked_, lastKeyboardPercent_, "Keyboard");
    bool mouseDoubtful = DoubtLowReading(mouseBattery, mouseWokeAt_, mouseRechecked_, lastMousePercent_, "Mouse");
    if (keyboardBattery.present && !keyboardDoubtful) {
        lastKeyboardPercent_ = keyboardBattery.percent;
    }
    if (mouseBattery.present && !mouseDoubtful) {
        lastMousePercent_ = mouseBattery.percent;
    }

    // The Spectrum thread stops sending to a device that sleeps (10 failed sends per second otherwise). The wake
    // above runs SetLighting, which turns it back on.
    if (!keyboardAwake) {
        spectrum_.keyboardEnabled = false;
    }
    if (!mouseAwake) {
        spectrum_.mouseEnabled = false;
    }

    // A device that starts or stops charging gets brightness and lighting again.
    int keyboardCharging = (keyboardAwake && keyboardBattery.charging) ? 1 : 0;
    int mouseCharging = (mouseAwake && mouseBattery.charging) ? 1 : 0;
    bool keyboardChargeChanged = keyboardCharging_ >= 0 && keyboardCharging_ != keyboardCharging;
    bool mouseChargeChanged = mouseCharging_ >= 0 && mouseCharging_ != mouseCharging;
    if (keyboardChargeChanged || mouseChargeChanged) {
        WriteLog("Charging state changed. Applying brightness and lighting.");
        SetBrightness();
        SetLighting();
    }
    keyboardCharging_ = keyboardCharging;
    mouseCharging_ = mouseCharging;

    // Keyboard mode check, once a minute while the keyboard answers.
    if (keyboardAwake) {
        TestKeyboardMode();
    }

    // Mouse low-battery blink: on at 5% or less, awake, not charging. Off otherwise (an asleep mouse cannot blink;
    // the blink starts again when it wakes still low).
    // [ZeroLabs] 2026-12-24 2:38 AM - edited: not on a doubtful reading right after a wake
    bool mouseLow = mouseAwake && !mouseDoubtful && !mouseBattery.charging && mouseBattery.percent <= kDangerPercent;
    if (mouseLow) {
        StartMouseWarning();
    } else {
        StopMouseWarning();
    }

    keyboardAwake_ = keyboardAwake ? 1 : 0;
    mouseAwake_ = mouseAwake ? 1 : 0;

    // [ZeroLabs] 2026-12-26 10:24 AM - added: a doubtful reading with no earlier level shows "--"
    // The app starts at 5 AM while the mouse sleeps, so at the first wake there is no last known level to show in
    // place of the doubtful 0%. The 0% then flashed in the widget for 3 s (2026-12-26, 10:20 AM). The device shows
    // as asleep ("--") until the 3 s recheck instead.
    Battery keyboardShown = keyboardBattery;
    Battery mouseShown = mouseBattery;
    if (keyboardDoubtful && lastKeyboardPercent_ < 0) {
        keyboardShown.present = false;
    }
    if (mouseDoubtful && lastMousePercent_ < 0) {
        mouseShown.present = false;
    }
    SetTexts(FormatBattery(keyboardShown.present, keyboardShown.percent, keyboardShown.charging),
             FormatBattery(mouseShown.present, mouseShown.percent, mouseShown.charging));

    // [ZeroLabs] 2026-12-24 2:38 AM - edited: no alert on a doubtful reading right after a wake
    if (!keyboardDoubtful) {
        UpdateLowBatteryAlert("Keyboard", keyboardBattery, keyboardAlertLevel_);
    }
    if (!mouseDoubtful) {
        UpdateLowBatteryAlert("Mouse", mouseBattery, mouseAlertLevel_);
    }

    auto to_icon = [](const Battery& battery) {
        BatteryIcon icon;
        icon.status = BatteryIcon::kAsleep;
        if (battery.present) {
            icon.status = battery.charging ? BatteryIcon::kCharging : BatteryIcon::kOk;
            icon.percent = battery.percent;
        }
        return icon;
    };
    // [ZeroLabs] 2026-12-26 10:24 AM - edited: the shown copies (see above)
    ShowStatus(to_icon(keyboardShown), to_icon(mouseShown));
}

// Charging check every 10 seconds: reads only the charging state (07 84) of both devices, and runs the full status
// update at once when it changed. Tested 2026-10-14: a 10-second read does NOT keep the devices awake.
void Device::TestChargingChange() {
    if (!hid_.IsOpen()) {
        return;
    }
    bool changed = false;
    for (bool keyboard : {true, false}) {
        std::vector<uint8_t> reply;
        if (!hid_.Exchange(keyboard, 0x07, 0x84, 0x02, {}, &reply)) {
            // [ZeroLabs] 2026-12-21 8:45 PM - edited: a device that stops answering is marked asleep here
            // Asleep or off. Marked within 10 s instead of at the minute check, so input after it counts as a wake
            // (ProbeWake). Only a failed (0x03) or timed-out (0x04) reply means the device is gone; a transport
            // error is the receiver (the minute check handles it), and a busy reply is a moment of traffic.
            int status = TurretHid::LastStatus();
            if (status == 0x03 || status == 0x04) {
                MarkAsleep(keyboard);
            }
            continue;
        }
        // [ZeroLabs] 2026-12-27 10:31 AM - added: an answer from a device marked asleep is a wake
        // On 2026-12-27 the mouse answered this check 11 s before the wake check after input saw the wake (keyboard:
        // 8 s), and its lighting was out of step meanwhile. The full status check below applies all settings to it.
        int awakeBefore = keyboard ? keyboardAwake_ : mouseAwake_;
        if (awakeBefore == 0) {
            WriteLog(std::string("Charging check: the ") + (keyboard ? "keyboard" : "mouse") + " answers.");
            changed = true;
        }
        int chargingNow = reply[1] == 1 ? 1 : 0;
        int chargingBefore = keyboard ? keyboardCharging_ : mouseCharging_;
        if (chargingBefore >= 0 && chargingBefore != chargingNow) {
            changed = true;
        }
    }
    if (changed) {
        UpdateStatus();
    }
}

// [ZeroLabs] 2026-12-21 8:45 PM - added: fast wake detection
// A sleeping device wakes on input, starts its own effect, and is then out of step with the other one. Before, the app
// saw the wake only at the next minute check. Now any new key or mouse input while a device sleeps runs that check at
// once, at most every 3 s, so the effects are back in step in about a second. Input from another keyboard or mouse
// also triggers it; the cost is one failed battery read.
void Device::ProbeWake() {
    bool someoneAsleep = keyboardAwake_ == 0 || mouseAwake_ == 0;
    if (!someoneAsleep || !hid_.IsOpen()) {
        return;
    }
    uint64_t inputTick = bridge_.LastInputTick();
    if (inputTick == 0 || inputTick == probedInputTick_) {
        return;
    }
    TimePoint now = Clock::now();
    if (now - lastWakeProbe_ < std::chrono::seconds(3)) {
        return;
    }
    probedInputTick_ = inputTick;
    lastWakeProbe_ = now;

    bool keyboardAnswers = keyboardAwake_ == 0 && hid_.Exchange(true, 0x07, 0x80, 0x02, {});
    bool mouseAnswers = mouseAwake_ == 0 && hid_.Exchange(false, 0x07, 0x80, 0x02, {});
    // [ZeroLabs] 2026-12-23 2:44 PM - edited: log only a wake check that finds a device awake
    // A "still asleep" line every 3 s while the mouse is in use filled the log.
    if (keyboardAnswers || mouseAnswers) {
        std::string found = keyboardAnswers && mouseAnswers ? "both devices" : (keyboardAnswers ? "the keyboard" : "the mouse");
        WriteLog("Wake check after input: " + found + " answers.");
    }
    if (keyboardAnswers || mouseAnswers) {
        // The full check applies all settings to a woken device.
        UpdateStatus();
        // [ZeroLabs] 2026-12-24 2:38 AM - edited: keeps an earlier check that UpdateStatus asked for (the 3 s recheck of a low reading)
        statusAt_ = std::min(statusAt_, Clock::now() + std::chrono::seconds(60));
    }
}

void Device::MarkAsleep(bool keyboard) {
    // [ZeroLabs] 2026-12-23 2:29 PM - added: log the sleep
    int& awake = keyboard ? keyboardAwake_ : mouseAwake_;
    if (awake != 0) {
        WriteLog(std::string(keyboard ? "Keyboard" : "Mouse") + " stopped answering: marked asleep.");
    }
    if (keyboard) {
        keyboardAwake_ = 0;
        spectrum_.keyboardEnabled = false;
    } else {
        mouseAwake_ = 0;
        spectrum_.mouseEnabled = false;
    }
}

// [ZeroLabs] 2026-12-23 2:42 PM - added: keep both awake
// Each device counts its sleep time only from its OWN input. Tested 2026-12-23: battery and charging reads, lighting
// commands, and sending the sleep timeout again (the same value or a changed one) do not restart that count. So the
// keyboard slept while the mouse was in use, and the other way round. Instead, while any key or mouse input came
// within a device's own timeout, that device gets the longest timeout (65520 s, 1092 min). Once the input is older
// than its own timeout, its own timeout goes back. A device measures from its last input, not from when the value
// was set, so it then sleeps at once: both sleep their own timeout after the last input from either one. Input from
// another keyboard or mouse also counts (the hooks do not say which device sent it).
namespace {
constexpr int kLongTimeout = 65520;
}

void Device::ManageKeepAwake() {
    if (!hid_.IsOpen()) {
        return;
    }
    Settings settings = store_.Get();
    if (!settings.keepBothAwake) {
        RestoreUserTimeouts();
        return;
    }
    uint64_t lastInput = bridge_.LastInputTick();
    uint64_t idleSeconds = lastInput == 0 ? UINT64_MAX : (GetTickCount64() - lastInput) / 1000;

    struct Target {
        bool keyboard;
        int awake;
        int userSeconds;
        bool& isLong;
    };
    Target targets[] = {
        {true, keyboardAwake_, settings.keyboardTimeout, keyboardLong_},
        {false, mouseAwake_, settings.mouseTimeout, mouseLong_},
    };
    for (Target& target : targets) {
        // A device already set to the longest time needs nothing.
        if (target.userSeconds >= kLongTimeout) {
            continue;
        }
        bool inUse = idleSeconds < static_cast<uint64_t>(target.userSeconds);
        const char* name = target.keyboard ? "Keyboard" : "Mouse";
        if (inUse && !target.isLong && target.awake == 1) {
            SetSleepTimeout(target.keyboard, kLongTimeout);
            if (TurretHid::LastStatus() == TurretHid::kStatusSuccess) {
                target.isLong = true;
                WriteLog(std::string(name) + ": kept awake (sleep timeout raised while there is input).");
            }
        }
        // [ZeroLabs] 2026-12-27 2:47 AM - added: no set-back tries to a device that sleeps
        // On 2026-12-27 the keyboard answered "busy" to the set-back, then slept, and the set-back was sent again every
        // 5 s for 4 minutes (all failed). A sleeping device cannot take it, and a wake sends its own timeout again
        // (SetAllSettings), so the flag is cleared here.
        if (!inUse && target.isLong && target.awake == 0) {
            target.isLong = false;
            continue;
        }
        if (!inUse && target.isLong) {
            SetSleepTimeout(target.keyboard, target.userSeconds);
            if (TurretHid::LastStatus() == TurretHid::kStatusSuccess) {
                target.isLong = false;
                WriteLog(std::string(name) + ": no input for its sleep timeout, own timeout set back (it sleeps now).");
            }
        }
    }
}

void Device::RestoreUserTimeouts() {
    if (!keyboardLong_ && !mouseLong_) {
        return;
    }
    Settings settings = store_.Get();
    if (keyboardLong_) {
        SetSleepTimeout(true, settings.keyboardTimeout);
        keyboardLong_ = false;
    }
    if (mouseLong_) {
        SetSleepTimeout(false, settings.mouseTimeout);
        mouseLong_ = false;
    }
    WriteLog("Own sleep timeouts set back.");
}

void Device::RestoreTimeoutsNow() {
    auto done = std::make_shared<std::promise<void>>();
    std::future<void> finished = done->get_future();
    Post([this, done] {
        RestoreUserTimeouts();
        done->set_value();
    });
    finished.wait_for(std::chrono::seconds(2));
}

// Mouse low-battery warning: at 5% or less, awake and not charging, the mouse blinks full red at 75% brightness:
// static red, then static black (effect "none" left the mouse red). The firmware has no blink effect.
void Device::MouseWarningStep() {
    Rgb color;
    if (!mouseWarningOn_) {
        color.red = 0xFF;
    }
    std::vector<uint8_t> args = {kNoStore, kZeroLed, 0x01, 0x00, 0x00, 0x01};
    AddColor(args, color);

    // A failed step means the mouse dropped off, which it does for a moment every time its cable is plugged in. Pause
    // the blink at once and check every second until it answers.
    if (!hid_.Exchange(false, 0x0F, 0x02, 0x09, args)) {
        warningAt_ = TimePoint::max();
        mouseWarningPaused_ = true;
        mouseRecheckCount_ = 0;
        recheckAt_ = Clock::now() + std::chrono::seconds(1);
        WriteLog("Mouse stopped answering during the blink. Blink paused, checking every second.");
        return;
    }
    mouseWarningOn_ = !mouseWarningOn_;
}

// Runs every second while the blink is paused. When the mouse answers, the full status check decides. After 30 s
// without an answer, the blink ends.
void Device::MouseRecheck() {
    mouseRecheckCount_++;
    std::vector<uint8_t> reply;
    if (!hid_.Exchange(false, 0x07, 0x84, 0x02, {}, &reply)) {
        if (mouseRecheckCount_ >= 30) {
            WriteLog("Mouse did not answer for 30 s. Blink ended.");
            StopMouseWarning();
        }
        return;
    }
    recheckAt_ = TimePoint::max();
    UpdateStatus();
}

void Device::StartMouseWarning() {
    if (mouseWarningActive_) {
        // Still low after a pause: resume the blink.
        if (mouseWarningPaused_) {
            mouseWarningPaused_ = false;
            warningAt_ = Clock::now();
            WriteLog("Mouse still low and not charging. Blink resumed.");
        }
        return;
    }
    WriteLog("Mouse battery low. Low-battery blink started.");
    // Take the mouse away from the Spectrum thread, so it cannot cover the blink.
    spectrum_.mouseEnabled = false;
    mouseWarningActive_ = true;
    mouseWarningOn_ = false;
    Send(false, 0x0F, 0x04, 0x03, {kVarStore, kZeroLed, kMouseWarningBrightness});
    warningAt_ = Clock::now();
}

void Device::StopMouseWarning() {
    if (!mouseWarningActive_) {
        return;
    }
    WriteLog("Low-battery blink stopped. Restoring the mouse lighting.");
    warningAt_ = TimePoint::max();
    recheckAt_ = TimePoint::max();
    mouseWarningPaused_ = false;
    mouseWarningActive_ = false;
    SetBrightness();
    SetLighting();
}
